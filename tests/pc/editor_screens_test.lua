-- Drives the in-game editor's screens as a player does, without the game.
-- The folder of the editor's Lua files comes as `...`:
--     luatest tests/pc/editor_screens_test.lua editor/
local folder = ...
local press

local texts = {}        -- what the last draw wrote: {x = , middle = , text = }
local fills = {}        -- what it filled: {x = , y = , w = , h = , color = }
local closed = false
local saved = {}        -- every yfm.project.save call: {folder = , name = , cards = , drops = , fusions = , equips = , rituals = , duelists = , passwords = , info = }
local played = {}       -- every yfm.project.play call's folder
local save_fails = false
local mods = {}         -- what yfm.project.list gives
local manifests = {}    -- what yfm.project.read gives, by folder
local on_screen = nil   -- the card the game shows, yfm.cards.on_screen

local ui = {unit = 1, touch = 0}
function ui.text_width(text) return 8 * ui.unit * (utf8.len(text) or 0) end
function ui.fill(x, y, w, h, color)
    if x == 0 and y == 0 and w == 960 and h == 720 then texts, fills = {}, {} return end -- the whole window: nothing is left
    fills[#fills + 1] = {x = x, y = y, w = w, h = h, color = color}
end
function ui.clip() end
function ui.text(x, middle, text, color) texts[#texts + 1] = {x = x, middle = middle, text = text, color = color} end
local pictures = {}     -- every ui.picture call: {x = , y = , w = , h = , source = , small = , see_through = , why = }
local picture_fails = {} -- the source whose picture cannot be read, with its why
local folders = {}      -- every ui.folder call
local folder_now = nil  -- the last one's
local order = {}        -- "folder" ("none" for no mod) and "picture", in the order they were called
function ui.folder(name)
    folders[#folders + 1] = name
    folder_now = name
    order[#order + 1] = name and "folder" or "none"
    return name
end
function ui.picture(x, y, w, h, source, small, see_through)
    local why = picture_fails[source]
    pictures[#pictures + 1] = {x = x, y = y, w = w, h = h, source = source, small = small, see_through = see_through,
                              why = why}
    order[#order + 1] = "picture"
    if why then return nil, why end
    return true
end
local chosen = {}       -- every ui.choose_picture call: {card = , why = }
local choose_why = nil  -- what the chooser refuses with, when it does
function ui.choose_picture(card)
    if not folder_now then return nil, "no mod's folder to put it in" end -- as the game (editor_ui.c)
    chosen[#chosen + 1] = {card = card, why = choose_why}
    if choose_why then return nil, choose_why end
    return true
end
local dropped = {}      -- every ui.drop_picture call: {folder = the folder said last, path = }
function ui.drop_picture(path)
    dropped[#dropped + 1] = {folder = folders[#folders], path = path}
    return true
end
function ui.close() closed = true end
function ui.include(name) return dofile(folder .. name) end

local cards = {count = 30, on_screen = nil}
local card_types = {}   -- the type of some cards, the disc's otherwise: card 4 is an equip
-- The disc's cards: 20, 24, 25 and 30 are Ritual cards (24 and 25 have a disc ritual, 20 and 30 the
-- entries the tests edit), the others monsters. 24 and 25 have a disc ritual and no other test
-- presses or edits them; 7 (Kuriboh) stays a monster, as the cards' tests edit it.
function cards.disc(id)
    return {id = id, name = id == 7 and "Kuriboh" or "Card " .. id, attack = 1000, defense = 500,
            description = "Text of card " .. id .. "\nin two lines.",
            password = id == 3 and "" or string.format("%08d", 10000000 + id), price = id * 10,
            level = 4, type = card_types[id] or ((id == 20 or id == 24 or id == 25 or id == 30) and 22 or 3),
            attribute = 1, star1 = 1, star2 = 2}
end
card_types[4] = dofile(folder .. "names.lua").equip_type

-- Two opponents, their pools small, so an edit of one can be worked out exactly. Simon Muran's deck has the
-- 16 cards the game deals one from; Teana's 10, under its 14, which the screen warns of.
local retail_deck = {}
for card = 1, 16 do retail_deck[card] = 128 end
local disc_pools = {
    [1] = {pow = {[1] = 1024, [2] = 1024}, bcd = {[1] = 2048}, tec = {[2] = 2048}, deck = retail_deck},
    [2] = {pow = {[7] = 2048}, bcd = {[7] = 2048}, tec = {[7] = 2048},
           deck = {[1] = 204, [2] = 204, [3] = 204, [4] = 204, [5] = 204, [6] = 204, [7] = 204, [8] = 204,
                   [9] = 204, [10] = 208}},
}
local pools = {count = 2, names = {[1] = "Simon Muran", [2] = "Teana"}}
function pools.disc(opponent, pool) return (disc_pools[opponent] or {})[pool] end

-- The disc's fusion table, as yfm.cards.fusions gives it: rows {low, high, result}.
local disc_fusions = {{1, 2, 3}, {1, 3, 4}, {2, 3, 4}, {7, 8, 9}}
function cards.fusions(limit)
    local out = {}
    for i = 1, math.min(#disc_fusions, limit or #disc_fusions) do out[i] = disc_fusions[i] end
    return out
end

-- The disc's equip table, as yfm.cards.equips gives it: pairs {equip, monster}. Card 4 is an equip.
local disc_equips = {{4, 1}, {4, 2}, {4, 3}, {4, 5}}
function cards.equips(limit)
    local out = {}
    for i = 1, math.min(#disc_equips, limit or #disc_equips) do out[i] = disc_equips[i] end
    return out
end

-- The disc's ritual table, as yfm.cards.rituals gives it: records {ritual, t1, t2, t3, result}.
-- 24 and 25 are the ritual cards the rituals' tests start from: no other test presses them.
local disc_rituals = {{24, 2, 3, 4, 5}, {25, 1, 2, 3, 9}}
function cards.rituals(limit)
    local out = {}
    for i = 1, math.min(#disc_rituals, limit or #disc_rituals) do out[i] = disc_rituals[i] end
    return out
end

local project = {}
function project.list() return mods end
function project.id_used() return false end
function project.read(name)
    local manifest = manifests[name]
    if manifest then return manifest end
    return nil, "cannot read " .. name
end
function project.save(name, title, changed, drops, fusions, equips, rituals, duelists, info, passwords, members, added, own)
    if save_fails == "raises" then error("the writer broke") end
    if save_fails then return nil, "disk full" end
    -- The pool edits are a list (project.lua pool_edits); the checks here ask for one by its opponent and pool.
    local by_opponent = {}
    for _, edit in ipairs(drops) do
        by_opponent[edit.opponent] = by_opponent[edit.opponent] or {}
        by_opponent[edit.opponent][edit.pool] = edit.body
    end
    saved[#saved + 1] = {folder = name, name = title, cards = changed, drops = by_opponent, list = drops, fusions = fusions,
                        equips = equips, rituals = rituals, duelists = duelists, passwords = passwords, info = info,
                        members = members, added = added, own = own}
    return true
end
function project.play(name)
    played[#played + 1] = name
    return nil, "no restart"
end

yfm = {ui = ui, cards = cards, project = project, pools = pools}

local default_list, default_read = project.list, project.read

-- A fresh editor, drawn once; `options` may give the mods and their manifests.
local function start(options)
    texts, closed, saved, played, save_fails = {}, false, {}, {}, false
    pictures, folders, order = {}, {}, {}
    picture_fails = options and options.picture_fails or {}
    chosen, choose_why = {}, options and options.choose_fails or nil
    dropped = {}
    mods, manifests = {}, {}
    cards.on_screen = options and options.on_screen or nil
    cards.on_screen_own = options and options.on_screen_own or nil
    cards.on_screen_duelist = options and options.on_screen_duelist or nil
    cards.on_screen_duelist_own = options and options.on_screen_duelist_own or nil
    cards.on_screen_ui = options and options.on_screen_ui or nil
    cards.on_screen_pack = options and options.on_screen_pack or nil
    cards.on_screen_tower = options and options.on_screen_tower or nil
    cards.on_screen_place = options and options.on_screen_place or nil
    cards.edit_now = options and options.edit_now or nil
    cards.game = options and options.game or nil
    project.list = options and options.list or default_list
    project.read = options and options.read or default_read
    project.apply = options and options.apply or nil
    if options then
        mods = options.mods or {}
        manifests = options.manifests or {}
    end
    dofile(folder .. "main.lua")
    draw(960, 720)
    -- A mod already there is opened by pressing its row.
    if options and options.open then press(options.open) end
end

local function show()
    texts, fills, pictures = {}, {}, {}
    draw(960, 720)
end

local function has(text)
    for _, t in ipairs(texts) do
        if t.text == text then return t end
    end
end

-- A text drawn as part of a longer line, e.g. a name inside "Copies 1  Simon Muran".
local function has_part(part)
    for _, t in ipairs(texts) do
        if t.text:find(part, 1, true) then return t end
    end
end

-- The first text that begins with `start`: a long line is cut to its room, with "...".
local function starts(start)
    for _, t in ipairs(texts) do
        if t.text:sub(1, #start) == start then return t end
    end
end

-- The button of a text: what was filled under it, its colour, and whether it was drawn disabled.
local function button_of(text)
    local t = has(text)
    assert(t, "no button: " .. tostring(text))
    local found
    for _, f in ipairs(fills) do
        if f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then found = f end
    end
    return found
end

function press(text)
    local t = has(text)
    assert(t, "no text to press: " .. tostring(text))
    event({type = "down", x = t.x, y = t.middle, button = 1})
    event({type = "up", x = t.x, y = t.middle, button = 1})
    show()
end

local function type(text)
    event({type = "text", text = text})
    show()
end

local function key(name)
    event({type = "key", key = name})
    show()
end

local checks = {}
local function check(name, f) checks[#checks + 1] = {name = name, f = f} end

-- The text drawn right after `label`: a label's value on the card, or a list's rows after Cancel.
local function after(label)
    for i, t in ipairs(texts) do
        if t.text == label then return texts[i + 1] and texts[i + 1].text end
    end
end

-- Whether Save has something to write: the bar's button answers a press.
local function project_unsaved()
    local before = #saved
    press("Save")
    return #saved > before
end

-- A new mod named `title`, its cards open.
local function create_mod(title)
    press("A new mod's name")
    type(title)
    press("Create")
end

check("1. a new mod opens its cards, nothing is written and Save is off", function()
    start()
    create_mod("My Mod 2!")
    assert(has("My Mod 2!"), "the bar shows the mod's name")
    assert(has("Search a name or number"), "the cards screen")
    assert(#saved == 0, "nothing is written yet")
    press("Save")
    assert(#saved == 0, "Save is off until something changes")
end)

check("3. a change is saved by card, and only what changed since", function()
    start()
    create_mod("My Mod 2!")
    press("Search a name or number")
    type("kuri")
    assert(has("007  Kuriboh"), "the list has Kuriboh")
    assert(not has("001  Card 1"), "and only Kuriboh")
    press("007  Kuriboh")
    press("1000") -- ATK
    type("2055")
    press("Save")
    assert(#saved == 1, "saved once")
    assert(saved[1].folder == "my-mod-2" and saved[1].name == "My Mod 2!")
    assert(saved[1].cards[7] and saved[1].cards[7].attack == 2050, "ATK in tens")
    assert(next(saved[1].cards, next(saved[1].cards)) == nil, "only card 7")
    press("kuri")
    key("end")
    for _ = 1, 4 do key("backspace") end
    press("001  Card 1")
    press("1000")
    type("1500")
    press("Save")
    assert(#saved == 2)
    assert(saved[2].cards[1] and saved[2].cards[1].attack == 1500)
    assert(next(saved[2].cards, next(saved[2].cards)) == nil, "only card 1, the other is saved")
    assert(saved[2].name == nil, "no name once it exists")
end)

check("2. a name with no letters, and a folder already used", function()
    start()
    press("A new mod's name")
    type("!!!")
    press("Create")
    assert(has("Give the new mod a name with letters or digits."), "the bar says why")
    assert(has("!!!") and not has("Search a name or number"), "and it stays on the mods screen")
    start({mods = {{name = "Other", folder = "my-mod-2"}}})
    create_mod("My Mod 2!")
    assert(has("There is a mod in the folder my-mod-2 already: open it below, or use another name."),
           "the bar says the folder is used")
    assert(has("My Mod 2!") and not has("Search a name or number"), "and it stays")
end)

-- The rows of the list open after `cancel`: the choice list under Cancel.
local function choices_after(cancel)
    local out, seen = {}, false
    for _, t in ipairs(texts) do
        if seen then out[#out + 1] = t.text
        elseif t.text == cancel then seen = true end
    end
    return out
end

check("4. a choice is written by its name, and Escape leaves it as it was", function()
    start()
    create_mod("My Mod 2!")
    press("001  Card 1")
    local current = after("Type")
    assert(current, "the type's name")
    press(current)
    assert(has("Cancel"), "the choices are open")
    local other
    for _, text in ipairs(choices_after("Cancel")) do
        if text ~= current then other = text break end
    end
    assert(other, "another type")
    press(other)
    assert(after("Type") == other, "the type is " .. other)
    press(other)
    key("escape")
    assert(not has("Cancel"), "Escape closes the choices")
    assert(after("Type") == other, "without a change")
end)

-- A mod with one card's ATK changed, ready to leave.
local function changed_mod()
    start()
    create_mod("My Mod 2!")
    press("001  Card 1")
    press("1000")
    type("1500")
end

check("5. leaving with changes asks, and each answer does its part", function()
    changed_mod()
    press("Back")
    assert(has("This mod has changes that are not saved."), "the bar asks")
    press("Keep editing")
    assert(has("Search a name or number"), "still here")
    press("Back")
    press("Discard")
    assert(has("Create") and not has("Search a name or number"), "back at the mods")
    assert(#saved == 0, "nothing written")
    changed_mod()
    press("Back")
    press("Save")
    assert(#saved == 1 and has("Create"), "saved and gone")
    changed_mod()
    save_fails = true
    press("Back")
    press("Save")
    -- The question stays up, and its bar says why (the editor is not left).
    assert(has("Keep editing") and has("disk full"), "stayed, and says why")
end)

check("6. Escape gives back the old name, then leaves, then closes", function()
    start()
    create_mod("My Mod 2!")
    press("001  Card 1")
    local name = after("Name")
    press(name)
    key("end")
    for _ = 1, #name do key("backspace") end
    assert(not has(name), "the name is emptied")
    key("escape")
    assert(has(name), "the old name again")
    key("escape")
    assert(has("Create") and not has("Search a name or number"), "left the mod")
    key("escape")
    assert(closed, "the editor is closed")
end)

check("6b. the keys to another card leave what was typed on the one it was typed for", function()
    start()
    create_mod("My Mod 2!")
    press("001  Card 1")
    press("1000")
    type("2500")
    key("down")
    assert(after("Name") == "Card 2" and has("1000"), "card 2, as the disc has it")
    type("9")
    key("enter")
    press("Save")
    assert(saved[1].cards[1].attack == 2500 and not saved[1].cards[2], "card 1 alone changed")
end)

check("6c. a question holds what is behind it", function()
    changed_mod()
    press("Back")
    press("003  Card 3")
    key("down")
    assert(after("Name") == "Card 1", "still card 1")
    key("escape")
    press("003  Card 3")
    assert(after("Name") == "Card 3", "answering again")
end)

check("7. playing asks, saves first, then plays and says why it could not", function()
    changed_mod()
    press("Play it")
    assert(has("The game restarts with this mod on. What you did not save in it is lost."), "the bar asks")
    press("Restart")
    assert(#saved == 1 and saved[1].folder == "my-mod-2", "saved first")
    assert(played[1] == "my-mod-2", "played that folder")
    assert(has("no restart"), "and the reason")
end)

check("8. an existing mod shows its changed card, and As on the disc resets it", function()
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", cards = {{replace = 2, attack = 3000}}}}})
    press("Old")
    assert(has("Search a name or number"), "the cards are open")
    assert(after("002  Card 2") == "changed" and after("001  Card 1") ~= "changed", "card 2 is changed")
    press("002  Card 2")
    assert(has("3000"), "with the mod's ATK")
    press("As on the disc")
    press("Save")
    assert(#saved == 1 and saved[1].cards[2], "card 2 written")
    assert(next(saved[1].cards[2]) == nil, "with no fields")
end)

check("8b. values no card can have are left alone and do not stop the editor", function()
    start({mods = {{name = "Odd", folder = "odd"}}, manifests = {odd = {name = "Odd", cards = {
        {replace = 2, type = {}, attribute = false, stars = {{}, 5000000000}, description = false, level = 3,
         name = "\255"}, "text", {replace = {}}}}}})
    press("Odd")
    press("002  Card 2")
    press("1000")
    type("1200")
    press("Save")
    local fields = saved[1].cards[2]
    assert(fields.attack == 1200 and fields.level == 3 and not fields.type and not fields.stars and not fields.name)
end)

check("8c. the first mod opened starts on the card the game shows, and says so", function()
    start({on_screen = 7})
    create_mod("My Mod 2!")
    assert(has("Kuriboh is on the screen: open or name a mod to change it."), "the bar says which card")
    assert(after("Name") == "Kuriboh", "and it is the card shown")
    press("Back")
    create_mod("Again!")
    assert(not has("Kuriboh is on the screen: open or name a mod to change it."), "only the first mod")
    assert(after("Name") == "Card 1", "the second starts at card 1")
end)

-- The bar's message keeps its room beside the title and the buttons, at every width: the tabs are a row of their own.
check("8e. the bar shows its whole message, at 960 and at 640 wide", function()
    for _, width in ipairs({960, 640}) do
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", cards = {{replace = 2, attack = 3000}}}}})
        press("Old")
        press("002  Card 2")
        press("3000")
        type("1500")
        press("Save")
        texts = {}
        draw(width, 720)
        assert(has("Saved."), width .. ": \"Saved.\" is shown whole")
        save_fails = true
        press("002  Card 2")
        press("1500")
        type("1600")
        press("Save")
        texts = {}
        draw(width, 720)
        assert(has("disk full"), width .. ": the reason is shown whole")
        save_fails = false
    end
end)

-- The tab of the screen shown looks chosen: the accent colour, its text as usual, not greyed; the other is a
-- normal button, and pressing the chosen one does nothing.
check("8f. the current tab looks chosen, and pressing it does nothing", function()
    local colors = dofile(folder .. "widgets.lua").colors
    start()
    create_mod("My Mod 2!")
    local function tab(title, chosen)
        local button = button_of(title)
        assert(button, title .. " is a button")
        if chosen then
            assert(button.color == colors.accent, title .. " is drawn in the accent colour")
            assert(button.color ~= colors.disabled, title .. " is not drawn disabled")
        else
            assert(button.color == colors.button, title .. " is a normal button")
        end
    end
    tab("Cards", true)
    tab("Drops", false)
    tab("Fusions", false)
    press("Cards")   -- the one shown: nothing happens
    assert(has("Search a name or number"), "still on the cards")
    press("Drops")
    tab("Drops", true)
    tab("Cards", false)
    assert(has("S/A-POW"), "the drops screen")
    press("Fusions")
    tab("Fusions", true)
    tab("Drops", false)
end)

-- --- fusions --------------------------------------------------------------

-- Picks a card in the picker the Fusions screen opens for one of a fusion's three.
local function pick(which, id)
    press(which)
    press("A name or number")
    type("card " .. id)
    press(string.format("%03d  Card %d", id, id))
end

check("8g. a fusion of two cards that do not fuse is added through the screen and saved", function()
    start()
    create_mod("My Mod 2!")
    press("Fusions")
    assert(has("001  Card 1 + Card 2"), "the disc's fusions are listed")
    pick("First card", 20)
    pick("Second card", 21)
    pick("Result card", 22)
    press("Add fusion")
    assert(has("020  Card 20 + Card 21"), "the new fusion is listed")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 20 and rules[1].with[2] == 21 and rules[1].result == 22, "the pair and its result")
    assert(not saved[1].drops or next(saved[1].drops) == nil, "nothing else written")
end)

check("8i. taking out a mod-added pair lets go of it: the buttons act on nothing", function()
    local colors = dofile(folder .. "widgets.lua").colors
    start()
    create_mod("My Mod 2!")
    press("Fusions")
    -- 20 + 21 is no disc fusion, so once taken out its row is gone from the list.
    pick("First card", 20)
    pick("Second card", 21)
    pick("Result card", 22)
    press("Add fusion")
    assert(has("020  Card 20 + Card 21"), "the new fusion is listed")
    press("020  Card 20 + Card 21")
    press("Take out")
    assert(not has("020  Card 20 + Card 21"), "the row is gone")
    assert(button_of("Take out").color == colors.disabled, "Take out is off: nothing is chosen")
    assert(button_of("As on the disc").color == colors.disabled, "As on the disc is off too")
end)

check("8g1. a rule of the file's taken out is saved as a null, once", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {4, 5}, result = 9}}}}})
    press("Fusions")
    press("004  Card 4 + Card 5")
    press("Take out")
    assert(not has("004  Card 4 + Card 5"), "the row is gone")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 4 and rules[1].with[2] == 5 and rules[1].result == nil, "the pair, no result")
    press("Save")
    assert(#saved == 1, "nothing unsaved: a second Save writes nothing")
end)

check("8g2. a fusion added on the screen and taken out before the Save writes nothing", function()
    start()
    create_mod("My Mod 2!")
    press("Fusions")
    pick("First card", 20)
    pick("Second card", 21)
    pick("Result card", 22)
    press("Add fusion")
    press("020  Card 20 + Card 21")
    press("Take out")
    assert(not has("020  Card 20 + Card 21"), "the row is gone")
    press("Save")
    assert(not saved[1] or not saved[1].fusions or next(saved[1].fusions) == nil, "nothing written for the pair")
end)

check("8g3. the row of a taken out rule stays gone after the Save, and the pair set anew is saved", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {4, 5}, result = 9}}}}})
    press("Fusions")
    press("004  Card 4 + Card 5")
    press("Take out")
    press("Save")
    assert(#saved == 1, "saved once")
    assert(not has("004  Card 4 + Card 5"), "the row is still gone after the Save")
    pick("First card", 4)
    pick("Second card", 5)
    pick("Result card", 9)
    press("Add fusion")
    assert(has("004  Card 4 + Card 5"), "the pair is listed again")
    press("Save")
    assert(#saved == 2, "saved twice")
    local rules = saved[2].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 4 and rules[1].with[2] == 5 and rules[1].result == 9, "the pair and its result")
end)

check("8g4. a pair whose file rule the editor cannot read is left alone", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {4, 5}, result = 9},
                                                       {with = {4, 5}, result = "other:card:1"}}}}})
    press("Fusions")
    assert(not project_unsaved(), "nothing to write as it is")
    -- A card changed: the fusions still write nothing.
    press("Cards")
    press("001  Card 1")
    press(after("ATK"))
    key("end")
    for _ = 1, 6 do key("backspace") end
    type("2000")
    press("Save")
    assert(#saved == 1, "saved once")
    assert(not saved[1].fusions or next(saved[1].fusions) == nil, "no fusion written")
    -- Taken out: one null, the row gone, and nothing after.
    press("Fusions")
    press("004  Card 4 + Card 5")
    press("Take out")
    press("Save")
    assert(#saved == 2, "saved twice")
    local rules = saved[2].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 4 and rules[1].with[2] == 5 and rules[1].result == nil, "the pair, no result")
    assert(not has("004  Card 4 + Card 5"), "the row is gone after the Save")
    press("Save")
    assert(#saved == 2, "a second Save writes nothing")
end)

check("8g6. a file nobody touched has nothing to save", function()
    local files = {
        {{remove = 4}},
        {{with = {2, 3}, result = 4}, {remove = 4}},
        {{with = {1, 3}, result = "other:card:1"}, {with = {2, 3}, result = 4}, {remove = 4}},
        {{with = {1, 3}, result = "other:card:1"}, {remove = 4}},
    }
    for i, fusions in ipairs(files) do
        start({mods = {{name = "Old", folder = "old"}}, open = "Old",
               manifests = {old = {name = "Old", fusions = fusions}}})
        press("Fusions")
        assert(not project_unsaved(), i .. ": nothing to write as it is")
    end
end)

check("8g7. a pair added on the screen is the only rule saved", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {2, 3}, result = 4}, {remove = 4}}}}})
    press("Fusions")
    pick("First card", 4)
    pick("Second card", 5)
    pick("Result card", 9)
    press("Add fusion")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 4 and rules[1].with[2] == 5 and rules[1].result == 9, "the pair and its result")
end)

check("8g9. As on the disc of a pair the file changed is saved as the disc's rule", function()
    for _, rule in ipairs({{with = {1, 2}, result = 5},
                           setmetatable({with = {1, 2}, result = false}, {__null = {result = true}})}) do
        start({mods = {{name = "Old", folder = "old"}}, open = "Old",
               manifests = {old = {name = "Old", fusions = {rule}}}})
        press("Fusions")
        press("001  Card 1 + Card 2")
        press("As on the disc")
        press("Save")
        assert(#saved == 1, "saved once")
        local rules = saved[1].fusions
        assert(rules and #rules == 1, "one rule written")
        assert(rules[1].with[1] == 1 and rules[1].with[2] == 2 and rules[1].result == 3, "the disc's result")
        assert(not has_part("mod "), "the row is the disc's: no mod")
        press("001  Card 1 + Card 2")
        assert(button_of("As on the disc").color == dofile(folder .. "widgets.lua").colors.disabled,
               "the row is the disc's: As on the disc is off")
        press("Save")
        assert(#saved == 1, "a second Save writes nothing")
    end
end)

check("8g10. a pair a remove took away, added again, is the one rule saved", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{remove = 4}}}}})
    press("Fusions")
    pick("First card", 1)
    pick("Second card", 3)
    pick("Result card", 4)
    press("Add fusion")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 1 and rules[1].with[2] == 3 and rules[1].result == 4, "the pair and its result")
end)

check("8g11. a result the file sets, set to it again on the screen, writes nothing", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {1, 2}, result = 5}}}}})
    press("Fusions")
    press("001  Card 1 + Card 2")
    pick("First card", 1)
    pick("Second card", 2)
    pick("Result card", 5)
    press("Add fusion")
    press("Save")
    assert(not saved[1] or not saved[1].fusions or next(saved[1].fusions) == nil, "nothing written for the pair")
end)

check("8g12. a file rule that says what the disc says is no mod, until the screen changes it", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {1, 2}, result = 3}}}}})
    press("Fusions")
    assert(has("001  Card 1 + Card 2") and not has_part("mod "), "the row is the disc's: no mod")
    press("001  Card 1 + Card 2")
    pick("First card", 1)
    pick("Second card", 2)
    pick("Result card", 5)
    press("Add fusion")
    assert(has_part("mod "), "changed on the screen: the row is the mod's")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 1 and rules[1].with[2] == 2 and rules[1].result == 5, "the pair and its result")
end)

check("8g13. a rule the disc already makes is no fusion to write", function()
    start()
    create_mod("My Mod 2!")
    press("Fusions")
    pick("First card", 1)
    pick("Second card", 2)
    pick("Result card", 3)
    press("Add fusion")
    press("Save")
    local s = saved[#saved]
    assert(s == nil or s.fusions == nil or next(s.fusions) == nil, "no fusion written: " .. tostring(s and s.fusions))
end)

check("8g14. a pair the file has twice is set once, and setting it again writes nothing", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {4, 5}, result = 9},
                                                        {with = {4, 5}, result = "other:card:1"}}}}})
    press("Fusions")
    press("004  Card 4 + Card 5")
    pick("First card", 4)
    pick("Second card", 5)
    pick("Result card", 8)
    press("Add fusion")
    press("Save")
    local rules = saved[#saved] and saved[#saved].fusions
    assert(rules and #rules == 1 and rules[1].with[1] == 4 and rules[1].with[2] == 5 and rules[1].result == 8,
           "one rule, 8: " .. tostring(rules and rules[1]))
    press("004  Card 4 + Card 5")
    pick("First card", 4)
    pick("Second card", 5)
    pick("Result card", 8)
    press("Add fusion")
    local count = #saved
    press("Save")
    assert(#saved == count or next(saved[#saved].fusions or {}) == nil, "a second Save writes no fusion")
end)

-- Draws and presses at a phone's size (1600x720, unit 2, touch 90 unless given), then puts it all back.
local function phone(f, width, height, unit, touch)
    width, height, unit, touch = width or 1600, height or 720, unit or 2, touch or 90
    local had_unit, had_touch = ui.unit, ui.touch
    ui.unit, ui.touch = unit, touch
    local function big()
        texts, fills, pictures = {}, {}, {}
        draw(width, height)
    end
    local function press_big(text)
        local t = has(text)
        assert(t, "no text to press: " .. tostring(text))
        event({type = "down", x = t.x, y = t.middle, button = 1})
        event({type = "up", x = t.x, y = t.middle, button = 1})
        big()
    end
    big()
    local ok, why = pcall(f, press_big)
    ui.unit, ui.touch = had_unit, had_touch
    show()
    if not ok then error(why, 0) end
end

-- Every text on the screen at 1600 wide, and the buttons' texts not over each other.
local function whole_at_phone()
    for _, t in ipairs(texts) do
        assert(t.x + ui.text_width(t.text) <= 1600, "past the right edge: " .. t.text)
    end
    local buttons = {}
    for _, t in ipairs(texts) do
        if button_of(t.text) then buttons[#buttons + 1] = t end
    end
    for i = 1, #buttons do
        for j = i + 1, #buttons do
            local one, other = buttons[i], buttons[j]
            assert(one.middle ~= other.middle or one.x + ui.text_width(one.text) <= other.x or
                   other.x + ui.text_width(other.text) <= one.x,
                   "two buttons' texts over each other: " .. one.text .. ", " .. other.text)
        end
    end
end

check("8g20. the Fusions screen at a phone's size: its rows on the screen, and a row's rule taken out", function()
    start({mods = {{name = "Old", folder = "old"}}, open = "Old",
           manifests = {old = {name = "Old", fusions = {{with = {1, 2}, result = 5}}}}})
    phone(function(press)
        press("Fusions")
        whole_at_phone()
        for _, prefix in ipairs({"001  Card 1 + Card 2", "001  Card 1 + Card 3", "002  Card 2 + Card 3"}) do
            local t = starts(prefix)
            assert(t and t.middle < 720, "the row is on the screen: " .. prefix)
        end
        press("001  Card 1 + Card 2")
        press("Take out")
        press("Save")
        assert(#saved == 1, "saved once")
        local rules = saved[1].fusions
        assert(rules and #rules == 1, "one rule written")
        assert(rules[1].with[1] == 1 and rules[1].with[2] == 2 and rules[1].result == nil, "the pair, no result")
    end)
end)

check("8g21. the Rituals screen at a phone's size: its rows on the screen, and a recipe shown", function()
    start()
    create_mod("My Mod 2!")
    phone(function(press)
        press("Rituals")
        whole_at_phone()
        -- A row's left text is the ritual's: its result, at its right, has a number too.
        local rows = {}
        for _, t in ipairs(texts) do
            if t.text:match("^%d%d%d  ") and t.middle < 720 and t.x < 400 then rows[#rows + 1] = t end
        end
        assert(#rows == #disc_rituals, "the rows are on the screen: " .. #rows)
        press(rows[1].text)
        -- The recipe takes the place of "Pick a ritual": its line is the right column's.
        local recipe
        for _, t in ipairs(texts) do
            if t.text:find(" = ", 1, true) and t.x > 700 and t.middle < 700 then recipe = t end
        end
        assert(recipe, "a row pressed shows its recipe: " .. (recipe and recipe.text or "no recipe"))
        assert(not has("Pick a ritual"), "and the prompt is gone")
    end)
end)

check("8g22. at a wide size the list is under the search, and the three buttons on one line", function()
    for _, size in ipairs({{1280, 720, 1, 0}, {960, 720, 1, 0}}) do
        local unit, touch = ui.unit, ui.touch
        ui.unit, ui.touch = size[3], size[4]
        start()
        create_mod("My Mod 2!")
        texts, fills, pictures = {}, {}, {}
        draw(size[1], 720)
        local tab = has("Fusions")
        assert(tab, size[1] .. ": the Fusions tab")
        event({type = "down", x = tab.x, y = tab.middle, button = 1})
        event({type = "up", x = tab.x, y = tab.middle, button = 1})
        texts, fills, pictures = {}, {}, {}
        draw(size[1], 720)
        local search = has("Search") or has("Card name or number")
        local row = starts("001  Card 1 + Card 2")
        assert(search and row, size[1] .. ": the search and a row")
        assert(row.middle > search.middle, size[1] .. ": the list is under the search")
        local one, two, three = starts("First card"), starts("Second card"), starts("Result card")
        assert(one and two and three and one.middle == two.middle and two.middle == three.middle,
               size[1] .. ": the three buttons on one line")
        ui.unit, ui.touch = unit, touch
    end
    show()
end)

check("8g8. both recipes of a result taken out are written as their pairs", function()
    start()
    create_mod("My Mod 2!")
    press("Fusions")
    press("001  Card 1 + Card 3")
    press("Take out")
    press("002  Card 2 + Card 3")
    press("Take out")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].fusions
    assert(rules and #rules == 2, "two rules written")
    assert(rules[1].with[1] == 1 and rules[1].with[2] == 3 and rules[1].result == nil and rules[1].remove == nil,
           "the first pair, no result")
    assert(rules[2].with[1] == 2 and rules[2].with[2] == 3 and rules[2].result == nil and rules[2].remove == nil,
           "the second pair, no result")
end)

check("8g5. a disc fusion taken out is written as before", function()
    start()
    create_mod("My Mod 2!")
    press("Fusions")
    press("001  Card 1 + Card 3")
    press("Take out")
    press("Save")
    local rules = saved[1] and saved[1].fusions
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].with[1] == 1 and rules[1].with[2] == 3 and rules[1].result == nil, "the pair, no result")
end)

check("8h. the fusions screen draws whole at 960 and at 640", function()
    for _, width in ipairs({960, 640}) do
        start()
        create_mod("My Mod 2!")
        press("Fusions")
        draw(width, 720)
        for _, text in ipairs({"Cards", "Drops", "Fusions", "First card", "Second card", "Result card",
                              "Add fusion", "Take out", "As on the disc", "Save", "001  Card 1 + Card 2"}) do
            assert(has(text), width .. ": " .. text .. " is drawn whole")
        end
    end
end)

-- --- equips ---------------------------------------------------------------

-- The Equips tab: an equip card chosen on the left, the monsters it fits on the right.
check("8j. an equip card gains a monster it does not fit, and loses one, through the screen and saved", function()
    local colors = dofile(folder .. "widgets.lua").colors
    start()
    create_mod("My Mod 2!")
    press("Equips")
    press("004  Card 4")                     -- the equip card
    assert(has("001  Card 1"), "the disc's monsters are listed")
    press("Add a monster")
    press("A name or number")
    type("card 6")
    press("006  Card 6")
    assert(has("006  Card 6"), "the new monster is listed")
    press("001  Card 1")
    press("Take it out")
    assert(not has("001  Card 1"), "the disc monster is gone")
    assert(button_of("Take it out").color == colors.disabled, "Take it out is off: nothing is chosen")
    press("Save")
    assert(#saved == 1, "saved once")
    local entries = saved[1].equips
    assert(entries and #entries == 1 and entries[1].card == 4, "one entry")
    assert(#entries[1].add == 1 and entries[1].add[1] == 6, "the added monster")
    assert(#entries[1].remove == 1 and entries[1].remove[1] == 1, "the removed one")
    assert(not saved[1].fusions or next(saved[1].fusions) == nil, "nothing else written")
end)

check("8k. the equips screen draws whole at 960 and at 640", function()
    for _, width in ipairs({960, 640}) do
        start()
        create_mod("My Mod 2!")
        press("Equips")
        press("004  Card 4")
        draw(width, 720)
        for _, text in ipairs({"Cards", "Drops", "Fusions", "Equips", "Add a monster", "Take it out",
                              "As on the disc", "Save", "001  Card 1"}) do
            assert(has(text), width .. ": " .. text .. " is drawn whole")
        end
    end
end)

check("8d. with no card on the screen, or one the disc lacks, card 1", function()
    start()
    create_mod("My Mod 2!")
    assert(after("Name") == "Card 1", "card 1")
    start({on_screen = 99})
    create_mod("My Mod 2!")
    assert(after("Name") == "Card 1", "a card the disc lacks is card 1")
end)

check("8e. a card the disc lacks is not named, and nothing is asked of it", function()
    -- yfm.cards.disc gives nothing past the disc's cards: a mod's card is not a row here.
    local disc = cards.disc
    cards.disc = function(id) return id <= cards.count and disc(id) or nil end
    start({on_screen = 7})
    create_mod("My Mod 2!")
    assert(has("Kuriboh is on the screen: open or name a mod to change it."), "a disc card is named")
    press("Back")
    start({on_screen = 31})   -- one past the 30 the test's yfm.cards.count has
    create_mod("My Mod 2!")
    assert(after("Name") == "Card 1", "a card the disc lacks leaves card 1")
    assert(not has("Card 31 is on the screen: open or name a mod to change it."), "and is not named")
    cards.disc = disc
end)

check("9. request_close is true with nothing unsaved and false otherwise", function()
    start()
    assert(request_close() == true, "nothing open")
    create_mod("My Mod 2!")
    assert(request_close() == true, "nothing changed")
    press("001  Card 1")
    press("1000")
    type("1500")
    assert(request_close() == false, "a change")
end)

-- --- rituals --------------------------------------------------------------

-- The disc's rituals of this test: 24 takes 2, 3, 4 and makes 5; 7 takes 1, 2, 3 and makes 9.

check("8j. a ritual's result is changed through the screen and saved", function()
    start()
    create_mod("My Mod 2!")
    press("Rituals")
    assert(has("024  Card 24"), "the disc's rituals are listed")
    press("024  Card 24")
    press("Card 5")   -- the result button, above the list
    press("A name or number")
    type("card 22")
    press("022  Card 22")
    assert(has("Card 2 + Card 3 + Card 4 = Card 22"), "the ritual's line is the new result")
    press("Save")
    assert(#saved == 1, "saved once")
    local rules = saved[1].rituals
    assert(rules and #rules == 1, "one rule written")
    assert(rules[1].card == 24 and rules[1].result == 22 and #rules[1].tributes == 3, "its card, result and tributes")
    assert(rules[1].tributes[1] == 2 and rules[1].tributes[3] == 4, "the disc's tributes kept")
end)

check("8k. a tribute is changed, and a condition is shown and left to mod.json", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", rituals = {{card = 30, tributes = {{type = "Dragon", max_level = 4}, 3, 4},
                                                       result = 5}}}}})
    press("Old")
    press("Rituals")
    press("030  Card 30")
    assert(starts("Dragon, max level 4 + Card 3 + Card 4 = Card 5"), "the condition reads as what it asks")
    assert(starts("This ritual's tributes have conditions: edit conditions in mod.json"), "and says where to edit it")
    press("Card 3")
    press("A name or number")
    type("card 20")
    press("020  Card 20")
    press("Save")
    local rule = saved[1].rituals[1]
    assert(rule.tributes[1].type == "Dragon" and rule.tributes[1].max_level == 4, "the condition is kept as it was")
    assert(rule.tributes[2] == 20, "the tribute changed")
end)

check("8l. taking a ritual out, and back to the disc's", function()
    local colors = dofile(folder .. "widgets.lua").colors
    start()
    create_mod("My Mod 2!")
    press("Rituals")
    press("024  Card 24")
    press("Take out")
    assert(has("Taken away"), "the ritual is taken away")
    press("Save")
    assert(saved[1].rituals[1].removed, "written as removed")
    -- 25 is on the disc: taken out, it stays listed, and As on the disc is on to bring it back.
    press("025  Card 25")
    press("Take out")
    assert(has("025  Card 25"), "the disc's ritual is still listed")
    assert(button_of("As on the disc").color ~= colors.disabled, "As on the disc is on for a taken out ritual")
    press("As on the disc")
    assert(starts("Card 1 + Card 2 + Card 3 = Card 9"), "the disc's recipe is back")
    assert(button_of("As on the disc").color == colors.disabled, "as the disc has it again")
end)

check("8m. a ritual the mod adds is listed, and taking it out lets go of it", function()
    local colors = dofile(folder .. "widgets.lua").colors
    -- 20 is no ritual on the disc: the mod makes it one.
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", rituals = {{card = 20, tributes = {1, 2, 3}, result = 5}}}}})
    press("Old")
    press("Rituals")
    assert(has("020  Card 20"), "the ritual is listed")
    press("020  Card 20")
    press("Take out")
    assert(not has("020  Card 20"), "the row is gone")
    assert(button_of("Take out").color == colors.disabled, "Take out is off: nothing is chosen")
    assert(button_of("As on the disc").color == colors.disabled, "As on the disc is off too")
end)

check("8n. a ritual with no recipe: its buttons work from an empty one", function()
    -- 30 has only an entry under a mod setting (one the mod declares), and the disc has no ritual
    -- for it: the row has no recipe at all (no tributes, no result), and Tribute 1 must still work.
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", settings = {{key = "hard_only", type = "bool"}},
                               rituals = {{card = 30, tributes = {1}, result = 5,
                                           setting = "hard_only", value = 1}}}}})
    press("Old")
    press("Rituals")
    press("030  Card 30")
    press("Tribute 1")
    press("A name or number")
    type("card 22")
    press("022  Card 22")
    assert(has("Card 22"), "the picked tribute is shown")
    assert(starts("Card 22 = never"), "the line has the tribute, and no result yet")
    assert(starts("Not saved yet: it needs a result"), "and says what is missing")
    -- Nothing is written, and it is unsaved all the same.
    assert(#(saved[1] and saved[1].rituals or {}) == 0, "nothing is written while it is incomplete")
    press("Save")
    assert(#saved == 0 or #(saved[1].rituals or {}) == 0, "a Save writes no incomplete entry")
    -- Tribute 2 is the next free place; Tribute 3 is past it, so disabled.
    local colors = dofile(folder .. "widgets.lua").colors
    assert(button_of("Tribute 2").color ~= colors.disabled, "Tribute 2 is the next free place")
    assert(button_of("Tribute 3").color == colors.disabled, "Tribute 3 is past it: disabled")
    press("Result")
    press("A name or number")
    type("card 20")
    press("020  Card 20")
    assert(not starts("Not saved yet"), "a result is there: nothing missing")
    press("Save")
    local written
    for _, write in ipairs(saved) do
        for _, rule in ipairs(write.rituals or {}) do
            if rule.card == 30 then written = rule end
        end
    end
    assert(written and written.tributes[1] == 22 and written.result == 20,
           "one entry, with the tribute and the result: " .. tostring(written and written.card) .. " " ..
           tostring(written and written.result))
end)

check("8o. an incomplete ritual is never lost silently: Save names it, Back stays, Play does not restart", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", settings = {{key = "hard_only", type = "bool"}},
                               rituals = {{card = 30, tributes = {1}, result = 5,
                                           setting = "hard_only", value = 1}}}}})
    press("Old")
    press("Rituals")
    press("030  Card 30")
    press("Tribute 1")
    press("A name or number")
    type("card 22")
    press("022  Card 22")   -- a tribute, no result: incomplete
    -- Save: the bar names the ritual and what it needs, not only "Saved.".
    press("Save")
    assert(starts("Saved, but Card 30 needs a result"), "Save names it: " .. tostring(starts("Saved")))
    assert(not has("Saved."), "and does not say only Saved.")
    -- Save and leave: the question stays, with the same message; the mod is not left.
    press("Back")
    assert(has("This mod has changes that are not saved."), "Back asks")
    press("Save")
    assert(has("Keep editing") and has("Discard"), "Save and leave stays: the question is up")
    assert(starts("Saved, but Card 30 needs a result"), "with the ritual named: " .. tostring(starts("Saved")))
    assert(not has("Create"), "and the mod is not left")
    -- Discard still leaves.
    press("Discard")
    assert(has("Create") and not has("Search a name or number"), "Discard leaves")
    -- Play it: Restart does not restart the game while the change is not saved.
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", settings = {{key = "hard_only", type = "bool"}},
                               rituals = {{card = 30, tributes = {1}, result = 5,
                                           setting = "hard_only", value = 1}}}}})
    press("Old")
    press("Rituals")
    press("030  Card 30")
    press("Tribute 1")
    press("A name or number")
    type("card 22")
    press("022  Card 22")
    press("Play it")
    press("Restart")
    assert(#played == 0, "the game is not restarted: the change would be lost")
    local said = starts("Saved, but Card 30 needs a result")
    assert(said, "and the bar says what is missing: " .. tostring(said and said.text))
    -- Completing it, then Restart, plays.
    press("Cancel")
    press("Result")
    press("A name or number")
    type("card 20")
    press("020  Card 20")
    press("Play it")
    press("Restart")
    assert(played[1] == "old", "a complete change plays")
end)

check("8q. a locked ritual shows its note, its buttons are off, and Save writes nothing", function()
    local colors = dofile(folder .. "widgets.lua").colors
    -- 30's entry names a card of another mod: the editor cannot read it, so it locks the card.
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", rituals = {{card = 30, tributes = {1}, result = "other_mod:card:1"}}}}})
    press("Old")
    press("Rituals")
    press("030  Card 30")
    assert(has("An entry names a card this editor does not know: edit it in mod.json"), "the note says why")
    for _, text in ipairs({"Tribute 1", "Tribute 2", "Tribute 3", "Result", "Take out", "As on the disc"}) do
        assert(button_of(text).color == colors.disabled, text .. " is off")
    end
    press("Save")
    assert(#saved == 0 or #(saved[1].rituals or {}) == 0, "Save writes nothing for it")
    -- A card playing by another's effect: locked too, with its own note (the tribute buttons too:
    -- the row's recipe is not the game's).
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", rituals = {{card = 20, tributes = {1}, result = 5}},
                               cards = {{replace = 20, effect = 24}}}}})
    press("Old")
    press("Rituals")
    press("020  Card 20")
    assert(has("Plays by another card's ritual (effect): edit it in mod.json"), "the effect's note")
    for _, text in ipairs({"Card 5", "Take out", "As on the disc"}) do
        assert(button_of(text).color == colors.disabled, text .. " is off")
    end
end)

check("8n. the Rituals screen draws whole at 960 and at 640", function()
    for _, width in ipairs({960, 640}) do
        start()
        create_mod("My Mod 2!")
        press("Rituals")
        press("024  Card 24")
        texts = {}
        draw(width, 720)
        for _, text in ipairs({"Cards", "Drops", "Decks", "Fusions", "Rituals", "Take out", "As on the disc",
                              "Save", "024  Card 24"}) do
            assert(has(text), width .. ": " .. text .. " is drawn whole")
        end
        local right = 0
        for _, t in ipairs(texts) do right = math.max(right, t.x + 8 * (utf8.len(t.text) or 0)) end
        assert(right <= width, width .. ": nothing is drawn past the right edge")
    end
end)

check("8r. the Duelists tab lists the mod's entries, renames one and saves it", function()
    local colors = dofile(folder .. "widgets.lua").colors
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", duelists = {
               {id = "a", copy = "Simon Muran", unlock = {wins = 2}},
               {id = "a", copy = "Teana"},
               7,
               {id = "c", copy = "Teana", name = "Old Name"},
           }}}})
    press("Old")
    press("Duelists")
    assert(has("This mod's duelists, as the game reads them."), "the tab says what it shows")
    assert(has("Slots depend on the other mods; duelists/<id>.json is not read here."), "and what it does not")
    assert(has("a  Simon Muran"), "the first entry is listed")
    assert(has("c  Old Name"), "and the named one")
    press("c  Old Name")
    assert(has("Identity: c"), "the chosen entry's identity")
    assert(has("Copies 2  Teana"), "its base")
    assert(not starts("Kept as they are"), "no badges is no line")
    -- The first entry has an unlock: a badge, shown read-only. Its name field is empty (it has none),
    -- and a name typed there is saved for its place.
    press("a  Simon Muran")
    assert(starts("Kept as they are: unlock"), "the unlock is a badge")
    press("Its name (none: its base's)")
    type("Fresh")
    assert(has("Fresh"), "the field shows the typed name")
    press("Save")
    local edits, all = nil, {}
    for _, write in ipairs(saved) do
        for _, edit in ipairs(write.duelists or {}) do all[#all + 1] = edit end
    end
    for _, edit in ipairs(all) do if edit.place == 1 and edit.name == "Fresh" then edits = {edit} end end
    assert(edits and #edits == 1,
           "the rename is handed to Save: " .. (edits and #edits or "none"))
    -- The refused duplicate is locked, and its neighbours' removal is refused while it is after them.
    press("a  Teana")
    assert(has("duelists[1]: a is already taken"), "the duplicate says why it is refused")
    assert(button_of("Remove").color == colors.disabled, "Remove is off: an entry after it renumbers")
end)

-- The searches that look for one name list in project.lua ranked()'s order: the names that begin with
-- what was typed first, then those with a word that begins with it, then the rest, each group by number.
-- The row pressed is the card shown on it, as the list and the click's row are the same order.
check("8y. the Cards screen lists a search in ranked()'s order, and a row is its card", function()
    local disc = cards.disc
    local named = {[1] = "The Bewitching Phantom Thief", [2] = "Witch's Apprentice", [3] = "Dark Witch"}
    cards.disc = function(id) local card = disc(id) if named[id] then card.name = named[id] end return card end
    start()
    create_mod("My Mod 2!")
    press("Search a name or number")
    type("witch")
    -- Old order: 1, 2, 3 (by number, matching anywhere).
    local at = {}
    for i, t in ipairs(texts) do at[t.text] = i end
    assert(at["002  Witch's Apprentice"] and at["003  Dark Witch"] and at["001  The Bewitching Phantom Thief"],
           "the three are listed")
    assert(at["002  Witch's Apprentice"] < at["003  Dark Witch"] and
           at["003  Dark Witch"] < at["001  The Bewitching Phantom Thief"],
           "a name that begins with it, then a word, then inside a word")
    -- The click's row and the list come from the same order: pressing a row shows that card.
    press("003  Dark Witch")
    assert(after("Name") == "Dark Witch", "the row pressed is the card shown: " .. tostring(after("Name")))
    cards.disc = disc
end)

check("8z. the duelist picker lists a search in ranked()'s order, and a row picks its duelist", function()
    local names = pools.names
    pools.names = {[1] = "The Bewitching Phantom Thief", [2] = "Witch's Apprentice"}
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old"}}})
    press("Old")
    press("Duelists")
    press("Add a duelist...")
    press("A stock duelist's name")
    type("witch")
    local at = {}
    for i, t in ipairs(texts) do at[t.text] = i end
    assert(at["002  Witch's Apprentice"] and at["001  The Bewitching Phantom Thief"], "both are listed")
    assert(at["002  Witch's Apprentice"] < at["001  The Bewitching Phantom Thief"],
           "a name that begins with it before one with it inside a word")
    press("002  Witch's Apprentice")
    press("An id")
    type("mine")
    press("Add")
    assert(has("mine  Witch's Apprentice"), "the row picked is the duelist added: " .. tostring(has("mine  Witch's Apprentice")))
    pools.names = names
end)

local Pools = dofile(folder .. "pools.lua")

check("8r. a name the C refuses (32 bytes) is refused by the screen, with a note", function()
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", duelists = {{id = "a", copy = "Simon Muran"}}}}})
    press("Old")
    press("Duelists")
    press("a  Simon Muran")
    press("Its name (none: its base's)")
    -- 16 two-byte letters are 32 bytes, and the C refuses them (editor_data.c collect_duelists:
    -- strlen >= DUELIST_NAME_BYTES), so the project and the screen do too, with a note.
    type(string.rep("é", 16))
    assert(has("A name is under 32 bytes"), "the refusal is said: 16 two-byte letters are 32 bytes")
    -- A refused name is not the field's (it shows the project's: empty), so 31 one-byte letters
    -- are typed in it instead: they are taken, and the note goes.
    press("Its name (none: its base's)")
    type(string.rep("n", 31))
    assert(not has("A name is under 32 bytes"), "31 letters are taken")
    press("Save")
    local named = false
    for _, write in ipairs(saved) do
        for _, edit in ipairs(write.duelists or {}) do
            if edit.name and #edit.name >= 32 then named = true end
        end
    end
    assert(not named, "no name of 32 bytes is handed to Save")
end)

check("8s. a duelist is added through the screen, and a taken id is refused there", function()
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", duelists = {{id = "taken", copy = "1"}}}}})
    press("Old")
    press("Duelists")
    press("Add a duelist...")
    press("An id")
    type("mine")
    press("A name (none: its base's)")
    type("Mine")
    press("Add")
    assert(has("mine  Mine"), "the entry is listed")
    press("mine  Mine")
    assert(has_part("they are in the Decks and Drops tabs"), "the added duelist says where its deck and drops are edited")
    press("Save")
    local edits = saved[1].duelists
    local added
    for _, edit in ipairs(edits or {}) do if edit.entry then added = edit.entry end end
    assert(edits and added and added.id == "mine", "the added entry is handed to Save")
    assert(added.copy == "Simon Muran" and added.name == "Mine", "a copy of the stock one, named")
    -- An id the mod has: refused, with why, and nothing is added.
    press("Add a duelist...")
    press("An id")
    type("taken")
    press("Add")
    assert(has("That id is taken"), "the id is taken")
    -- A bad id: none at all.
    press("Cancel")
    press("Add a duelist...")
    press("Add")
    assert(has("Give it an id"), "an empty id is refused")
    press("Cancel")
    assert(starts("taken  "), "back at the list")
    assert(not starts("  "), "nothing added")
end)

check("8u. every row with an id says where its deck and drops are edited, and they are listed there", function()
    -- The mod.json's "id" is what the game names a duelist's identity with (duelists.c read_one_duelist:
    -- "<mod>:<key>"), not the folder: here the folder is "old" and the id "renamed-mod".
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {id = "renamed-mod", name = "Old", duelists = {
               {id = "a", copy = "Simon Muran"},
               {id = "r", replace = "Teana"},
               {copy = "1"},
           }}}})
    press("Old")
    press("Duelists")
    press("a  Simon Muran")
    assert(has_part("they are in the Decks and Drops tabs"),
           "a file entry, not added, says where its deck and drops are edited")
    press("r  Teana")
    assert(has_part("its stock duelist's, in the Decks and Drops tabs"), "a replacement says whose they are")
    press("#2  Simon Muran")
    assert(not has_part("Decks and Drops tabs"), "an entry without an id has no pools of its own to edit")
    assert(has_part("give it an id"), "it says to give it one")
end)

check("8w. a duelist the mod adds is in the Drops and Decks tabs, and its edits go under its identity", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {id = "renamed-mod", name = "Old",
                               duelists = {{id = "a", copy = "Simon Muran", name = "Dark Simon"}, {copy = "1"}}}}})
    press("Old")
    press("Drops")
    assert(has("Dark Simon"), "it is listed after the stock ones")
    press("Dark Simon")
    press("Add a card")
    press("A name or number")
    type("20")
    press("020  Card 20")
    press("Save")
    assert(#saved == 1 and saved[1].list and #saved[1].list == 1, "one pool is written")
    local edit = saved[1].list[1]
    assert(edit.name == "renamed-mod:a" and edit.pool == "pow" and #edit.own == 0, "under its identity")
end)

check("8x. drops under a name another mod may take are shown, and say where they are", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", duelists = {{id = "a", copy = "Simon Muran", name = "Dark Simon"}},
                               drops = {["Dark Simon"] = {pow = {["20"] = 2048}}}}}})
    press("Old")
    press("Drops")
    press("Add a card")
    press("Dark Simon")
    assert(has_part('mod.json has drops under "Dark Simon"'), "it says under what name")
    assert(not has("Add a card") and not has("Take out") and not has("Cancel"), "and they are not edited here")
    press("B/C/D")
    assert(not has("Add a card"), "nor its other pools, which would go in that entry")
    press("Decks")
    press("Dark Simon")
    assert(has("Add a card"), "its deck is")
end)

check("8v. the name note goes with the row it is about, and the Add panel says a name too long", function()
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {id = "old", name = "Old", duelists = {
        {id = "a", copy = "Simon Muran"}, {id = "b", copy = "Teana"}}}}})
    press("Old")
    press("Duelists")
    press("a  Simon Muran")
    press("Its name (none: its base's)")
    type(string.rep("Ã©", 16))
    assert(has("A name is under 32 bytes"), "the refusal is shown")
    press("b  Teana")
    assert(not has("A name is under 32 bytes"), "another row has no note of the last one")
    press("a  Simon Muran")
    press("Its name (none: its base's)")
    type(string.rep("Ã©", 16))
    assert(has("A name is under 32 bytes"), "again")
    press("Remove")
    assert(not has("A name is under 32 bytes"), "a removal clears it")
    -- The Add panel: a name of 32 bytes is refused by add_duelist, and said.
    press("Add a duelist...")
    press("An id")
    type("made")
    press("A name (none: its base's)")
    type(string.rep("Ã©", 16))
    press("Add")
    assert(has("A name is under 32 bytes"), "the Add panel says the name is too long")
    assert(not has("made  "), "and nothing is added")
end)

check("8t. the Duelists screen draws whole at 960 and at 640", function()
    for _, width in ipairs({960, 640}) do
        local manifest = {name = "Old", duelists = {{id = "a", copy = "Simon Muran", ai = {search = 10}}}}
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = manifest}})
        press("Old")
        press("Duelists")
        press("a  Simon Muran")
        texts = {}
        draw(width, 720)
        for _, text in ipairs({"Cards", "Rituals", "Duelists", "Add a duelist...", "Remove", "Save",
                              "Identity: a", "Copies 1  Simon Muran", "Kept as they are: ai"}) do
            assert(has(text), width .. ": " .. text .. " is drawn whole")
        end
        assert(has_part("Simon Muran"), width .. ": Simon Muran is drawn")
        local right = 0
        for _, t in ipairs(texts) do right = math.max(right, t.x + 8 * (utf8.len(t.text) or 0)) end
        assert(right <= width, width .. ": nothing is drawn past the right edge")
    end
end)

-- Enters a card into the pool shown with `weight`: "Add a card", its name searched, then the weight -- which a
-- pick puts the focus in, its number whole, so it is typed straight.
local function give(id, weight)
    press("Add a card")
    press("A name or number")
    type("card " .. id)
    press(string.format("%03d  Card %d", id, id))
    type(tostring(weight))
    key("enter")
end

-- The field with the focus: the text drawn over the accent box (widgets.lua's field), or nil. A field is drawn
-- as an accent box with a darker one inside, then its text (a placeholder while it is empty).
local function focused_field()
    local at
    for i, f in ipairs(fills) do
        if f.color == dofile(folder .. "widgets.lua").colors.accent and fills[i + 1] and fills[i + 1].h < f.h then
            at = f
        end
    end
    if not at then return nil end
    for _, t in ipairs(texts) do
        if t.middle > at.y and t.middle < at.y + at.h and t.x >= at.x and t.x < at.x + at.w then return t.text end
    end
    return ""
end

-- The focused field is in sight: its box is inside the screen (a touch screen draws it first).
local function focused_in_sight()
    local at
    for i, f in ipairs(fills) do
        if f.color == dofile(folder .. "widgets.lua").colors.accent and fills[i + 1] and fills[i + 1].h < f.h then
            at = f
        end
    end
    assert(at, "a field has the focus")
    return at.y >= 0 and at.y + at.h <= 720
end

-- The proof: from a new mod, drop-missing-cards' drops for Simon Muran entered through the Drops screen.
check("10. drop-missing-cards' Simon Muran drops are entered through the screen and saved", function()
    start()
    create_mod("My Mod 2!")
    press("Drops")
    press("S/A-POW")
    give(20, 40)
    give(21, 30)
    give(22, 20)
    press("B/C/D")
    give(20, 20)
    give(21, 20)
    press("Save")
    assert(#saved == 1, "saved once")
    local drops = saved[1].drops
    assert(drops and drops[1], "the drops of opponent 1")
    local want = {pow = {[20] = 40, [21] = 30, [22] = 20}, bcd = {[20] = 20, [21] = 20}}
    for pool, weights in pairs(want) do
        local edit = drops[1][pool]
        assert(edit, pool .. " written")
        local listed = {}
        for card, weight in pairs(edit) do
            if card ~= "replace" then listed[card] = weight end
        end
        local applied = Pools.apply(disc_pools[1][pool], listed, edit.replace)
        assert(applied, pool .. " applies")
        local total = 0
        for _, weight in pairs(applied) do total = total + weight end
        assert(total == 2048, pool .. " adds up to 2048")
        for card, weight in pairs(weights) do
            assert(applied[card] == weight, pool .. " card " .. card .. " is " .. tostring(applied[card]))
        end
    end
    assert(not saved[1].drops[2] or next(saved[1].drops[2]) == nil, "nothing of another opponent")
end)

-- --- decks ----------------------------------------------------------------

check("11. the Decks tab shows the opponents' decks, and an edit of one is saved as its deck", function()
    start()
    create_mod("My Mod 2!")
    press("Decks")
    assert(has("Simon Muran"), "the opponents are listed")
    assert(has("Weight"), "the deck's weights are shown, as the drops'")
    give(20, 300)
    press("Save")
    assert(#saved == 1 and saved[1].drops and saved[1].drops[1], "the deck is written under the opponent")
    local edit = saved[1].drops[1].deck
    assert(edit and edit[20] == 300, "with the card's weight")
    assert(saved[1].drops[2] == nil, "and nothing of the other opponent")
    -- And it is a valid edit: the game applies it to the retail deck and deals a deck from it, the card added
    -- and every weight of the deck kept.
    local after = Pools.apply(retail_deck, {[20] = 300}, edit.replace == true, true)
    assert(after, "the deck the game makes from the written edit is a deck")
    assert(after[20] == 300 and Pools.total(after) == 2048, "the card added, the deck scaled to its 2048")
    for card = 1, 16 do assert(after[card] and after[card] > 0, "and the retail deck's cards kept") end
end)

check("12. a deck under 14 cards is warned of, not stopped", function()
    start()
    create_mod("My Mod 2!")
    press("Decks")
    press("Teana")
    assert(has("The game keeps the old deck under 14 cards."), "the warning")
    press("005  Card 5")
    assert(has("Weight") and has("204"), "the card is chosen, its weight the disc's share")
    texts = {}
    draw(960, 720)
    assert(has("The game keeps the old deck under 14 cards."), "still warned while it is under 14")
    press("Save")
    assert(#saved == 0, "nothing changed, nothing written")
    -- A weight that would leave one card is refused by the game's rules, not by the screen: the pool stays.
    press("204")
    type("2048")
    key("return")
    assert(has("Add a card") and has("The game keeps the old deck under 14 cards."), "the screen goes on")
    press("Save")
    assert(#saved == 0, "and the refused deck is written nowhere")
end)

check("13. a fixed deck is shown read-only, and kept as it was", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", decks = {Teana = {fixed = true, [7] = 40}}}}})
    press("Old")
    press("Decks")
    press("Teana")
    assert(starts("This deck is fixed by the mod"), "why it is read-only")
    assert(not has("Add a card"), "nothing is offered to change it")
    -- The deck shown is the fixed one itself, not the disc's retail deck.
    assert(has("007  Kuriboh") and has("40"), "its own cards and copies")
    assert(not has("001  Card 1"), "nothing of the disc's deck")
    assert(starts("a fixed deck: edit it in mod.json"), "where it is edited")
    press("Save")
    assert(#saved == 0, "and nothing is written")
end)

check("13b. a fixed deck the game does not use is said so, with why, and the weighted deck is shown", function()
    -- 39 copies: the game leaves the fixed deck out (tables.c read_fixed_deck).
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", decks = {Teana = {fixed = true, [7] = 39}}}}})
    press("Old")
    press("Decks")
    press("Teana")
    assert(starts("The fixed deck is not used: it is 39 cards, not 40"), "why it is not used")
    assert(not starts("This deck is fixed by the mod"), "so it is not shown as the deck")
    assert(has("Add a card"), "the weighted deck is the one edited")
    -- "fixed" in quotes is no fixed deck either (tables.c read_deck_entry).
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", decks = {Teana = {fixed = "true", [7] = 40}}}}})
    press("Old")
    press("Decks")
    press("Teana")
    assert(starts("The fixed deck is not used: \"fixed\" is not true"), "a \"fixed\" in quotes is not used")
end)

-- The tabs keep the bar's message its room at every width (8e), and the Decks screen fits too.
check("14. the Decks screen draws at 960 and at 640 wide without clipping", function()
    for _, width in ipairs({960, 640}) do
        start()
        create_mod("My Mod 2!")
        press("Decks")
        texts = {}
        draw(width, 720)
        local right = 0
        for _, t in ipairs(texts) do right = math.max(right, t.x + 8 * (utf8.len(t.text) or 0)) end
        assert(right <= width, width .. ": nothing is drawn past the right edge")
        assert(not has("S/A-POW"), width .. ": the drops' pool buttons are not here")
        assert(has("Weight"), width .. ": the deck's weight field is")
    end
end)

-- --- adding a card: the focus goes from the search to the weight --------------------------------

-- The Drops screen of a new mod, the first pool shown.
local function drops()
    start()
    create_mod("My Mod 2!")
    press("Drops")
end

check("15. Add a card puts the focus in Search, touch or not", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        drops()
        press("Add a card")
        assert(focused_field() == "A name or number", touch .. ": the search has the focus")
        if touch > 0 then assert(focused_in_sight(), touch .. ": and is in sight") end
        type("20")
        assert(has_part("020  Card 20"), touch .. ": typed at once")
    end
    ui.touch = 0
end)

check("16. Enter in Search picks the first card found, touch or not", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        drops()
        press("Add a card")
        type("card 2")
        key("enter")
        assert(not has("Cancel"), touch .. ": the search is closed")
        assert(focused_field() == "1024", touch .. ": the weight has the focus: " .. tostring(focused_field()))
        if touch > 0 then assert(focused_in_sight(), touch .. ": and is in sight") end
        type("7")
        key("enter")
        assert(has_part("002  Card 2"), touch .. ": the first card found is in the pool")
    end
    ui.touch = 0
end)

check("17. Enter in Search with nothing found does nothing: the search stays, with the focus", function()
    drops()
    press("Add a card")
    type("no card has this")
    key("enter")
    assert(has("Cancel"), "the search is still open")
    assert(focused_field() == "no card has this", "with its text and the focus: " .. tostring(focused_field()))
    type("!")
    assert(focused_field() == "no card has this!", "typing goes on in it")
end)

check("18. a pick puts the focus in Weight with its number whole, a card already in the pool too", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        drops()
        press("Add a card")
        type("")
        press("001  Card 1")   -- in the pool already: 1024
        assert(focused_field() == "1024", touch .. ": the weight has the focus: " .. tostring(focused_field()))
        if touch > 0 then assert(focused_in_sight(), touch .. ": and is in sight") end
        type("5")
        key("enter")
        press("Save")
        local edit = saved[1].drops[1].pow
        local applied = Pools.apply(disc_pools[1].pow, edit, edit.replace)
        assert(applied and applied[1] == 5, touch .. ": the whole number replaced: " .. tostring(applied and applied[1]))
    end
    ui.touch = 0
end)

check("19. Enter in Weight ends the edit: what is typed next changes nothing", function()
    drops()
    press("Add a card")
    type("card 20")
    key("enter")
    type("20")
    key("enter")
    assert(focused_field() == nil, "the weight is left")
    type("9")
    press("Save")
    local edit = saved[1].drops[1].pow
    assert(Pools.apply(disc_pools[1].pow, edit, edit.replace)[20] == 20, "the weight stays as it was entered")
end)

check("20. choosing a card of the list already there does not take the focus to Weight", function()
    drops()
    press("001  Card 1")
    assert(focused_field() == nil, "no focus in Weight")
    press("001  Card 1")
    assert(focused_field() == nil, "nor does another press: on a phone the keyboard would open")
    key("down")
    press("Take out")
    press("Save")
    local edit = saved[1].drops[1].pow
    assert((edit[2] or 0) == 0 and edit[1] ~= 0, "the keys go on moving: card 2 was the one chosen")
end)

check("21. one entry, from the first key to the pool: Add, a name, Enter, 20, Enter", function()
    drops()
    press("Add a card")
    type("card 20")
    key("enter")
    type("20")
    key("enter")
    press("Save")
    assert(saved[1] and saved[1].drops[1] and saved[1].drops[1].pow, "the pool is written")
    local edit = saved[1].drops[1].pow
    local applied = Pools.apply(disc_pools[1].pow, edit, edit.replace)
    assert(applied and applied[20] == 20, "the card is in the pool at 20: " .. tostring(applied and applied[20]))
end)

check("22. two entries in a row", function()
    drops()
    local function entry(id, weight)
        press("Add a card")
        type("card " .. id)
        key("enter")
        type(tostring(weight))
        key("enter")
    end
    entry(20, 20)
    entry(21, 30)
    press("Save")
    local edit = saved[1].drops[1].pow
    local applied = Pools.apply(disc_pools[1].pow, edit, edit.replace)
    assert(applied and applied[20] == 20 and applied[21] == 30,
           "both: " .. tostring(applied and applied[20]) .. " " .. tostring(applied and applied[21]))
end)

check("23. Escape or Cancel in Search leaves no focus behind, and the done of the field is not lost", function()
    drops()
    press("Add a card")
    type("20")
    key("escape")
    assert(focused_field() == nil and has("Cancel"), "Escape leaves the field first")
    key("escape")
    assert(focused_field() == nil and not has("Cancel"), "then the search")
    press("Add a card")
    type("20")
    press("Cancel")
    assert(focused_field() == nil, "no focus after Cancel")
    assert(not has("Cancel"), "and the search is gone")
end)

check("24. a locked pool offers no add, so nothing there takes the focus", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", duelists = {{id = "a", copy = "Simon Muran", name = "Dark Simon"}},
                               drops = {["Dark Simon"] = {pow = {["20"] = 2048}}}}}})
    press("Old")
    press("Drops")
    press("Add a card")
    press("Dark Simon")
    assert(not has("Add a card") and not has("Cancel"), "no add on a pool only shown")
    assert(focused_field() == nil, "and no focus")
end)

check("25. what is typed before the next draw goes to the field the focus was given to, in order", function()
    drops()
    local add = has("Add a card")
    for _, e in ipairs({{type = "down", x = add.x, y = add.middle, button = 1}, {type = "up", x = add.x, y = add.middle, button = 1},
                        {type = "leave", x = 0, y = 0}, {type = "text", text = "card "}, {type = "text", text = "20"},
                        {type = "key", key = "enter"}, {type = "text", text = "3"}, {type = "text", text = "0"},
                        {type = "key", key = "enter"}}) do event(e) end
    show()
    assert(focused_field() == nil and not has("Cancel"), "the entry is done")
    press("Save")
    local edit = saved[1].drops[1].pow
    assert(edit[20] == 30 and not saved[1].drops[2], "card 20 at 30, of the duelist it was typed for")
end)

check("25b. Escape typed ahead comes after what was typed before it", function()
    drops()
    local add = has("Add a card")
    for _, e in ipairs({{type = "down", x = add.x, y = add.middle, button = 1}, {type = "up", x = add.x, y = add.middle, button = 1},
                        {type = "text", text = "card 20"}, {type = "key", key = "enter"}, {type = "text", text = "30"},
                        {type = "key", key = "escape"}}) do event(e) end
    show()
    assert(focused_field() == nil and has("Add a card"), "Escape left the weight, not the screen")
    press("Save")
    assert(saved[1].drops[1].pow[20] == 30, "and the card has the weight typed before it")
end)

check("25c. and so does a press", function()
    drops()
    local add = has("Add a card")
    local function tap(x, y) event({type = "down", x = x, y = y, button = 1}) event({type = "up", x = x, y = y, button = 1}) end
    tap(add.x, add.middle)
    for _, e in ipairs({{type = "text", text = "card 20"}, {type = "key", key = "enter"}, {type = "text", text = "30"}}) do event(e) end
    tap(has("Teana").x, has("Teana").middle)
    show()
    press("Save")
    assert(saved[1].drops[1].pow[20] == 30 and not saved[1].drops[2], "the weight went to the duelist it was typed for")
end)

check("26. the cards the mod changes come first in the drops, marked, and one taken out can come back", function()
    drops()
    give(20, 20)
    assert(has("020  Card 20").middle < has("001  Card 1").middle, "the light card added is above the heavy ones")
    assert(has("added  20  1.0%") and not has_part("changed  1"), "marked, and the others, only scaled, are not")
    press("001  Card 1")
    press("Take out")
    assert(has("taken out"), "a card of the disc taken out stays, and says so")
    press("001  Card 1")
    press("0")
    type("50")
    key("enter")
    assert(has("changed  50  2.4%") and not has("taken out"), "a weight brings it back")
    press("Save")
    local edit = saved[1].drops[1].pow
    assert(edit[1] == 50 and edit[20] == 20 and edit[2] == nil, "and what is saved are the two")
end)

-- --- the card's text ------------------------------------------------------------

-- The card's Text button, which has as much of the text as fits.
local function open_text()
    if has("Effects, frame, text") then press("Effects, frame, text") end
    local t = assert(starts("Text of card 1"), "the card's text")
    press(t.text)
end

-- The lines the text takes, as the pane says it: beside the field while a finger's keyboard is up.
local function says_lines(count)
    return has(count .. " of 8") or starts("Text: " .. count .. " of 8 lines")
end

-- The field of several lines, its box, and whether the screen's tabs are there.
local function writing_box()
    local field = dofile(folder .. "widgets.lua").colors.field
    local best
    for _, f in ipairs(fills) do if f.color == field and (not best or f.h > best.h) then best = f end end
    return best, has("Drops") ~= nil
end

check("26b. on a phone the text is written above the keyboard, the tabs giving way to it", function()
    ui.touch = 44
    start()
    create_mod("My Mod 2!")
    open_text()
    local box, tabs = writing_box()
    assert(box.y + box.h <= 720 * 45 // 100 + 1, "the whole field is above it: " .. box.y + box.h)
    assert(box.h >= 4 * 20, "with room for some lines: " .. box.h)
    assert(not tabs and has("2 of 8"), "the tabs are gone, the count beside it")
    assert(has("Done").x < box.x, "and the button at its left, where no bar of the phone lies over it")
    press("Done")
    assert(has("Password") and has("Done"), "which goes back to the pane before")
    press("Done")
    assert(not has("Done") and has("Type"), "and that one to the card")
    open_text()
    key("escape")
    box, tabs = writing_box()
    assert(tabs and has("Text: 2 of 8 lines"), "they are back when the field is left")
    ui.touch = 0
    start()
    create_mod("My Mod 2!")
    open_text()
    assert(has("Drops") and has("Text: 2 of 8 lines"), "with no finger all stays")
end)

check("27. a card's text is written in its own pane, in the game's lines, and only a changed one is saved", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        open_text()
        assert(says_lines(2) and has("Text of card 1") and has("in two lines."), touch .. ": the disc's, as it stands")
        press("Done")
        assert(has("Save") and not project_unsaved(), touch .. ": looking at it changes nothing")
        open_text()
        type(" More words that go past")
        assert(says_lines(3) and has("in two lines. More ") and has("words that go past"), touch .. ": broken as the game breaks it")
        key("enter")
        type("Last")
        assert(says_lines(4) and has("Last"), touch .. ": Enter breaks a line")
        press("Done")
        press("Save")
        assert(saved[1].cards[1].description == "Text of card 1\nin two lines. More words that go past\nLast",
               touch .. ": saved: " .. tostring(saved[1].cards[1].description))
    end
    ui.touch = 0
end)

check("28. an emptied text is the disc's again, and Escape leaves the field, then the pane", function()
    start()
    create_mod("My Mod 2!")
    open_text()
    for _ = 1, 40 do key("backspace") end
    assert(has("Text: 1 of 8 lines"), "empty while it is typed")
    key("escape")
    assert(has("in two lines.") and has("Done"), "the disc's text is back, the pane still open")
    key("escape")
    assert(has("Password") and has("Done"), "then the pane before")
    key("escape")
    assert(not has("Done") and has("Type"), "then the card")
    assert(not project_unsaved(), "and nothing is changed")
end)

check("28b. a mod's empty text is the disc's, and its card is not changed", function()
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {name = "Old", cards = {{replace = "Card 1", description = ""}, {replace = "Card 2", description = "Mine"}}}}})
    press("Old")
    press("Effects, frame, text")
    assert(starts("Text of card 1"), "the disc's is shown")
    press("002  Card 2")
    press("Effects, frame, text")
    assert(has("Mine") and has("changed"), "and a text of the mod's is its own")
end)

check("29. more lines than the card shows are said", function()
    start()
    create_mod("My Mod 2!")
    open_text()
    for _ = 1, 7 do key("enter") type("x") end
    assert(has("Text: 9 lines, the card shows 8 at a time"), "nine")
end)

check("30. a text's lines are the ones cards.c encode_description makes", function()
    local lines = dofile(folder .. "card_text.lua").lines
    for _, case in ipairs({
        {"aaaaaaaaa bbbbbbbbbb", "aaaaaaaaa bbbbbbbbbb"},            -- twenty letters are a line
        {"aaaaaaaaaa bbbbbbbbbb", "aaaaaaaaaa |bbbbbbbbbb"},         -- twenty-one are two
        {"a  b\n\nc", "a  b||c"},                                  -- a break where it stands, an empty line too
        {"abcdefghijklmnopqrstuvwxyz z", "abcdefghijklmnopqrstuvwxyz |z"}, -- a word is never cut
        {"aaaaaaaaaaaaaaaaa {f8 0B 03}", "aaaaaaaaaaaaaaaaa {f8 0B 03}"},  -- an icon is two letters wide,
        {"aaaaaaaaaaaaaaaaaa {f8 0B 03}", "aaaaaaaaaaaaaaaaaa |{f8 0B 03}"},
        {"aaaaaaaaaaaaaaaaaaa{f8 0A 01}", "aaaaaaaaaaaaaaaaaaa{f8 0A 01}"}, -- a color none
        {"\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9} bbbbbbbbbb", "\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9}\u{e9} bbbbbbbbbb"},
        {"", ""},
    }) do
        local got = {}
        for k, line in ipairs(lines(case[1])) do got[k] = case[1]:sub(line.first, line.last) end
        assert(table.concat(got, "|") == case[2], case[1] .. ": " .. table.concat(got, "|"))
    end
end)

-- --- what the mod says of itself ------------------------------------------------

check("31. the Mod screen writes the mod's name, author, version and description, and only what changed", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", author = "Ana", version = 2}}})
        press("Old")
        press("Mod")
        assert(has("Ana") and has("2") and has_part("old, which stay"), touch .. ": as the file has it")
        assert(not project_unsaved(), touch .. ": nothing to save")
        press("Ana")
        key("end")
        type(" B")
        key("enter")
        press("Description")
        local label = has("Description")
        event({type = "down", x = label.x + 120, y = label.middle, button = 1})
        event({type = "up", x = label.x + 120, y = label.middle, button = 1})
        show()
        type("One line")
        key("enter")
        type("Two")
        key("escape")
        press("Save")
        local last = saved[#saved]
        assert(last.info.author == "Ana B" and last.info.description == "One line\nTwo", touch .. ": the two written")
        assert(last.info.version == nil and last.name == nil, touch .. ": the others not")
        assert(not project_unsaved(), touch .. ": and all is saved")
    end
    ui.touch = 0
end)

check("31b. on a phone the description is written above the keyboard too", function()
    ui.touch = 44
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", description = "Mine"}}})
    press("Old")
    press("Mod")
    press("Mine")
    local box, tabs = writing_box()
    assert(box.y + box.h <= 720 * 45 // 100 + 1 and box.h >= 4 * 20 and not tabs, "above it, in the tabs' place: " .. box.y .. " " .. box.h)
    key("escape")
    assert(select(2, writing_box()) and has("Author"), "and the rest is back")
    ui.touch = 0
end)

check("32. a mod is renamed, an emptied name is the one it had, and an emptied author is taken away", function()
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", author = "Ana"}}})
    press("Old")
    press("Mod")
    local name = has("Name")
    event({type = "down", x = name.x + 300, y = name.middle, button = 1})
    show()
    for _ = 1, 3 do key("backspace") end
    key("enter")
    assert(has("Old") and not project_unsaved(), "never without a name: it is the one it had")
    event({type = "down", x = name.x + 300, y = name.middle, button = 1})
    show()
    for _ = 1, 3 do key("backspace") end
    type("New")
    key("enter")
    press("Ana")
    key("end")
    for _ = 1, 3 do key("backspace") end
    key("enter")
    press("Save")
    assert(saved[#saved].info.author == "", "taken away")
    assert(saved[#saved].name == "New", "renamed: " .. tostring(saved[#saved].name))
end)

check("33. a new mod's name is changed before its first Save", function()
    start()
    create_mod("My Mod 2!")
    press("Mod")
    local name = has("Name")
    event({type = "down", x = name.x + 500, y = name.middle, button = 1})
    show()
    key("end")
    type("?")
    key("enter")
    press("Save")
    assert(saved[1] and saved[1].name == "My Mod 2!?" and saved[1].folder == "my-mod-2", "written, its folder the same")
    assert(not project_unsaved(), "and saved")
end)

check("34. a card's password and price are typed in the pane beside its text, and only they are saved", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Effects, frame, text")
        assert(has("10000001") and has("10"), touch .. ": the disc's")
        press("10000001")
        type("42")
        assert(has("42"), touch .. ": as it is typed")
        assert((has("42").middle == has("Search a name or number").middle) == (touch > 0),
               touch .. ": in the first line while a finger's keyboard is up")
        key("enter")
        assert(has("00000042") and has("Done"), touch .. ": its zeros when it is done, and the pane whole again")
        press("10")
        type("1234567")
        key("enter")
        assert(has("123456"), touch .. ": a price, not in tens, of six digits at most")
        press("Done")
        assert(has("changed"), touch .. ": the card is marked")
        press("Save")
        local edits = saved[#saved].passwords
        assert(#edits == 1 and edits[1].card == 1 and edits[1].password == "00000042" and edits[1].price == 123456, touch .. ": saved")
        assert(next(saved[#saved].cards) == nil and not project_unsaved(), touch .. ": and nothing else")
        press("As on the disc")
        press("Effects, frame, text")
        assert(has("10000001") and project_unsaved(), touch .. ": as on the disc, still to save")
    end
    ui.touch = 0
end)

check("35. a card with no password, and one with another card's", function()
    start()
    create_mod("My Mod 2!")
    press("003  Card 3")
    press("Effects, frame, text")
    press("None")
    type("10000001")
    key("enter")
    assert(has("Card 1 has this password too: the game gives that card"), "the lower number has it")
    press("001  Card 1")
    press("Effects, frame, text")
    assert(has("Card 3 has this password too: the game gives this one"), "seen from the other")
    press("10000001")
    key("backspace")
    key("enter")
    assert(has("None") and not has_part("has this password"), "an emptied one is none")
    press("003  Card 3")
    press("As on the disc")
    press("Effects, frame, text")
    assert(has("None") and not has_part("has this password"), "and two cards with none are no twins")
end)

check("36. passwords the editor cannot read are left alone, and said", function()
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", passwords = "what"}}})
    press("Old")
    press("Effects, frame, text")
    assert(starts("Passwords: the mod.json") and not has("10000001"), "no fields")
    assert(starts("Text of card 1") and not project_unsaved(), "the text is still there")
end)

check("37. a card's frame and tags", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Effects, frame, text")
        press("By its type")
        assert(has("Gold (monster)") and has("Its type's, never orange"), touch .. ": the frames to pick from")
        press("Cancel")
        assert(has("By its type") and has("Tags") and not project_unsaved(), touch .. ": back in the pane, nothing changed")
        press("By its type")
        press("Purple")
        assert(has("Purple") and has("Tags"), touch .. ": picked, and back in the pane")
        press("god, hero")
        type("dark ,god,, dark")
        assert((has("dark ,god,, dark").middle == has("Search a name or number").middle) == (touch > 0), touch .. ": as it is typed")
        key("enter")
        assert(has("dark, god"), touch .. ": each word once")
        press("Save")
        local card = saved[#saved].cards[1]
        assert(card.frame == "Purple" and #card.tags == 2 and card.tags[1] == "dark" and card.tags[2] == "god", touch .. ": saved")
        press("Done")
        press("As on the disc")
        press("Save")
        assert(next(saved[#saved].cards[1]) == nil, touch .. ": as on the disc, neither is written")
    end
    ui.touch = 0
end)

check("38. Escape in the list of frames goes back to the pane", function()
    start()
    create_mod("My Mod 2!")
    press("Effects, frame, text")
    press("By its type")
    key("escape")
    assert(has("Tags") and has("Done"), "the pane")
    key("escape")
    assert(has("Type") and not has("Done"), "then the card")
end)

-- The button beside a label: its own text may be in the list of cards too.
local function press_beside(text)
    local label = has(text)
    event({type = "down", x = label.x + 120, y = label.middle, button = 1})
    event({type = "up", x = label.x + 120, y = label.middle, button = 1})
    show()
end

check("39. the card a Magic, Trap or Ritual card plays as is picked from the disc's of its type", function()
    start()
    create_mod("My Mod 2!")
    assert(not has("Effect"), "a monster has none")
    press("004  Card 4")
    assert(has("Type") and not has("Effect"), "nor an equip")
    press("020  Card 20")
    assert(has("Effect") and starts("020  Card 20"), "a ritual card plays as itself")
    press_beside("Effect")
    local title, rituals = assert(has("Plays as"), "the list"), {}
    for _, t in ipairs(texts) do if t.x >= title.x and t.text:match("^%d%d%d  ") then rituals[#rituals + 1] = t end end
    assert(#rituals == 4 and rituals[2].text == "024  Card 24" and rituals[4].text == "030  Card 30", "the disc's rituals alone")
    event({type = "down", x = rituals[2].x + 5, y = rituals[2].middle, button = 1})
    event({type = "up", x = rituals[2].x + 5, y = rituals[2].middle, button = 1})
    show()
    assert(has("Type") and has("024  Card 24"), "picked, and back on the card")
    press("Save")
    assert(saved[1].cards[20].effect == 24, "saved")
    press_beside("Effect")
    press("Cancel")
    assert(has("Type") and not project_unsaved(), "nothing picked")
    press("As on the disc")
    press("Save")
    assert(next(saved[2].cards[20]) == nil, "as on the disc, none is written")
end)

check("40. notes are written in their own pane, and are no change of the card", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Effects, frame, text")
        press("None")
        type("The main boss card, not done yet: its drops, its deck and its ritual")
        key("enter")
        type("Later")
        assert(has("Later"), touch .. ": on a line of its own")
        local line = starts("The main boss card")
        assert(line.x + ui.text_width(line.text) <= 1280 and #line.text > 20, touch .. ": broken by the pane's width: " .. line.text)
        if touch > 0 then assert(has("Done").x < line.x, "the button beside it") end
        press("Done")
        assert(has("Tags") and starts("The main boss"), touch .. ": back in the pane")
        press(starts("The main boss").text)
        key("escape")
        assert(has("Done") and not has("Tags"), touch .. ": Escape leaves the field")
        key("escape")
        assert(has("Tags") and has("Done"), touch .. ": then the notes, for the pane before")
        press("Done")
        assert(not has("changed"), touch .. ": the card is the disc's")
        press("Save")
        assert(saved[1].cards[1].notes == "The main boss card, not done yet: its drops, its deck and its ritual\nLater", touch .. ": saved")
    end
    ui.touch = 0
end)

-- --- the card's picture ---------------------------------------------------------

-- The Picture pane of a card: the button that opens it, what it draws, and where.
local function picture_tests()
    local colors = dofile(folder .. "widgets.lua").colors

    -- The Picture pane of the card shown, opened from its "more" page.
    local function open_picture()
        press(has("Effects, frame, text") and "Effects, frame, text" or "Password, frame, text")
        press(has("The mod's") and "The mod's" or "The disc's")
        assert(has("Battle and Library"), "the picture pane is open")
    end

    check("40a. the Picture button shares the Effects line of a monster, and is alone for another card", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        press("Effects, frame, text")
        local button, effects = button_of("The disc's"), button_of("No effects")
        assert(button and effects, "both buttons are there")
        assert(button.y == effects.y, "on one line")
        assert(button.x >= effects.x + effects.w or effects.x >= button.x + button.w, "and side by side")
        press("Done")
        press("020  Card 20")
        press("Password, frame, text")
        assert(has("The disc's") and not has("Effects"), "a card that is no monster has no Effects line")
        local alone, others = button_of("The disc's"), {}
        for _, t in ipairs(texts) do
            -- The list of cards, on the left, has a row there too.
            if t.x >= has("Picture").x and t.text ~= "Picture" and t.text ~= "The disc's" and t.middle == has("Picture").middle then
                others[#others + 1] = t.text
            end
        end
        assert(#others == 0, "nothing else beside it: " .. table.concat(others, ", "))
    end)

    check("40b. the button says the mod's picture when the entry has one", function()
        for _, entry in ipairs({{art = "a.png"}, {thumbnail = "t.png"}}) do
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {name = "Old", cards = {{replace = 1, art = entry.art, thumbnail = entry.thumbnail}}}}})
            press("Old")
            press("Effects, frame, text")
            assert(button_of("The mod's"), "the mod's, for " .. (entry.art or entry.thumbnail))
            assert(not has("The disc's"), "not the disc's")
        end
    end)

    check("40c. the pane draws the mod's big and small pictures, see-through, and says whose", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", cards = {{replace = 1, art = "a.png", art_transparent = true}}}}})
        press("Old")
        open_picture()
        assert(#pictures == 2, "two pictures drawn: " .. #pictures)
        assert(pictures[1].source == "a.png" and not pictures[1].small and pictures[1].see_through == true, "the big one")
        assert(pictures[2].source == "a.png" and pictures[2].small and pictures[2].see_through == true, "the small one")
        assert(pictures[2].w < pictures[1].w, "the small one narrower")
        assert(#folders == 1 and folders[1] == "old", "the project's folder is given: " .. tostring(folders[1]))
        assert(table.concat(order, " ") == "none folder picture picture",
               "what was kept is let go, then the folder, then the pictures: " .. table.concat(order, " "))
        local under = {}
        for i, t in ipairs(texts) do under[t.text] = texts[i + 1] and texts[i + 1].text end
        assert(under["Battle and Library"] == "a.png", "the big one's place and whose")
        assert(under["Hand and field"] == "a.png", "the small one's")
    end)

    check("40d. a card of no entry draws the disc's own, twice", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        assert(#pictures == 2, "two pictures: " .. #pictures)
        assert(pictures[1].source == "1" and not pictures[1].small, "the disc's card 1, big")
        assert(pictures[2].source == "1" and pictures[2].small, "and small")
        local own = 0
        for _, t in ipairs(texts) do own = own + (t.text == "The disc's own" and 1 or 0) end
        assert(own == 2, "said twice: " .. own)
    end)

    check("40e. a mod's picture that cannot be read gives way to the disc's, with why", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", cards = {{replace = 1, art = "a.png"}}}},
               picture_fails = {["a.png"] = "not a PNG it could read"}})
        press("Old")
        open_picture()
        local sources = {}
        for i, p in ipairs(pictures) do sources[i] = (p.small and "small " or "big ") .. p.source end
        local all = table.concat(sources, "; ")
        assert(#pictures == 4, "each picture asked twice: " .. all)
        assert(table.concat(sources, "; ", 1, 2) == "big a.png; big 1", "the big one: " .. all)
        assert(table.concat(sources, "; ", 3, 4) == "small a.png; small 1", "the small one: " .. all)
        local reason = has("a.png: not a PNG it could read")
        assert(reason, "the reason is written")
        assert(reason.color == colors.text, "in the text's colour: " .. tostring(reason.color))
    end)

    check("40f. a thumbnail that cannot be read gives way to the art, never to the disc's", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", cards = {{replace = 1, art = "a.png", thumbnail = "t.png"}}}},
               picture_fails = {["t.png"] = "cut short"}})
        press("Old")
        open_picture()
        assert(#pictures == 3, "three calls: " .. #pictures)
        assert(pictures[1].source == "a.png" and not pictures[1].small, "the big one is the art")
        assert(pictures[2].source == "t.png" and pictures[2].small, "the small one asks the thumbnail")
        assert(pictures[3].source == "a.png" and pictures[3].small, "then the art")
        for _, p in ipairs(pictures) do assert(p.source ~= "1", "never the disc's") end
        assert(has("t.png: cut short"), "and says why the thumbnail could not be read")
        local under = {}
        for i, t in ipairs(texts) do under[t.text] = texts[i + 1] and texts[i + 1].text end
        assert(under["Battle and Library"] == "a.png" and under["Hand and field"] == "t.png", "each picture has its own file said")
    end)

    check("40g. the disc's own picture failing is said, and does not stop the pane", function()
        start({picture_fails = {["1"] = "the disc cannot be read"}})
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        assert(has("the disc cannot be read"), "the reason is written")
        assert(has("Done"), "the pane is still there")
    end)

    check("40h. Done and Escape go back to the card's page", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press("Done")
        assert(has("The disc's") and has("Password"), "back at the card's page")
        press("The disc's")
        key("escape")
        assert(has("The disc's") and has("Password"), "Escape goes back too")
        key("escape")
        assert(has("Type") and not has("The disc's"), "then to the card")
    end)

    check("40i. the pane fits at 640x480, 1280x720 and on a phone of 1600x720, and its pictures have room", function()
        -- The phone's numbers are the A22's: everything twice as large, and a row a finger's size, 90 pixels.
        for _, size in ipairs({{640, 480, 1, 0}, {640, 480, 1, 44}, {1280, 720, 1, 0}, {1280, 720, 1, 44}, {1600, 720, 2, 90}}) do
            local width, height = size[1], size[2]
            local where = width .. "x" .. height .. ", touch " .. size[4] .. ": "
            ui.unit, ui.touch = 1, 0
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {name = "Old", cards = {{replace = 1, art = "a.png"}}}},
                   picture_fails = {["a.png"] = "not a picture the game can read"}})
            press("Old")
            open_picture()
            texts, fills, pictures = {}, {}, {}
            ui.unit, ui.touch = size[3], size[4]
            draw(width, height)
            assert(#pictures == 4, where .. "the mod's two, which fail, and the disc's two: " .. #pictures)
            local big, small = pictures[2], pictures[4]
            local left = width * 2 // 5 + 24 * ui.unit
            local title, hand = starts("Ba"), starts("Ha") -- cut short in the narrow window
            for _, t in ipairs(texts) do -- each file stands under its own title
                if t.text == "a.png" then
                    local over = t.middle < hand.middle and title or hand
                    assert(t.middle > over.middle, where .. "the file under its title: " .. over.text)
                end
            end
            assert(title.middle < hand.middle, where .. "the big one's words first")
            assert(big.h >= 90 * ui.unit and small.h >= 24 * ui.unit, where .. "pictures of a size to see: " .. big.h .. ", " .. small.h)
            local boxes = {}
            local function box(what, x, y, w, h)
                assert(x >= left and x + w <= width and y >= 0 and y + h <= height, where .. "inside the right part: " .. what)
                for _, b in ipairs(boxes) do
                    assert(x >= b.x + b.w or b.x >= x + w or y >= b.y + b.h or b.y >= y + h, where .. what .. " over " .. b.what)
                end
                boxes[#boxes + 1] = {what = what, x = x, y = y, w = w, h = h}
            end
            box("the big picture", big.x, big.y, big.w, big.h)
            box("the small picture", small.x, small.y, small.w, small.h)
            -- Every text of the pane, and every button as its whole box: none over another, none out of the pane.
            local said, seen = 0, {}
            for _, t in ipairs(texts) do
                if t.x >= left and t.middle >= big.y then -- under the pane's first line: no tab of the bar
                    said = said + 1
                    local b
                    for _, f in ipairs(fills) do
                        if f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then b = f end
                    end
                    if b and not seen[b] then
                        seen[b] = true
                        box(t.text .. "'s button", b.x, b.y, b.w, b.h)
                    elseif not b then
                        box(t.text, t.x, t.middle - 8 * ui.unit, ui.text_width(t.text), 16 * ui.unit)
                    end
                end
            end
            assert(said >= 7, where .. "the lines of the pictures, their buttons and why: " .. said)
        end
        ui.unit, ui.touch = 1, 0
    end)

    -- The Choose button of a block: the first (the smaller y), or the second.
    local function press_choose(second)
        local found
        for _, t in ipairs(texts) do
            if t.text == "Choose..." and (not found or (second and t.middle > found.middle) or
                                         (not second and t.middle < found.middle)) then
                found = t
            end
        end
        assert(found, second and "no second Choose" or "no first Choose")
        event({type = "down", x = found.x, y = found.middle, button = 1})
        event({type = "up", x = found.x, y = found.middle, button = 1})
        show()
    end

    check("40j. the picture pane's buttons: there, and off while the card has no picture of its own", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        assert(button_of("The disc's again").color == colors.disabled, "The disc's again is off")
        assert(button_of("See-through: no").color == colors.disabled, "the see-through is off")
        assert(not has("Small as big"), "and no thumbnail button")
        local chooses = {}
        for _, t in ipairs(texts) do if t.text == "Choose..." then chooses[#chooses + 1] = t end end
        assert(#chooses == 2 and chooses[1].middle ~= chooses[2].middle, "a Choose for each block")
    end)

    check("40k. Choose for the big one: its answer sets the art, and Save writes it", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        assert(chosen[#chosen].card == 1, "the card is asked for")
        event({type = "picture", card = 1, path = "images/card-001-1.png"})
        show()
        assert(has("images/card-001-1.png"), "the pane says the file")
        press("Save")
        assert(saved[1].cards[1].art == "images/card-001-1.png", "saved as the art")
        assert(saved[1].cards[1].thumbnail == nil, "and no thumbnail")
    end)

    check("40l. Choose for the small one gives the thumbnail, and keeps the art", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/card-001-1.png"})
        show()
        press_choose(true)
        event({type = "picture", card = 1, path = "images/card-001-2.png"})
        show()
        press("Save")
        assert(saved[1].cards[1].art == "images/card-001-1.png", "the art kept")
        assert(saved[1].cards[1].thumbnail == "images/card-001-2.png", "the thumbnail set")
    end)

    check("40m. the answer for card 1 comes while card 2, or another tab, is shown", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        press("002  Card 2")
        assert(event({type = "picture", card = 1, path = "images/card-001-1.png"}), "it asks for a new drawing")
        show()
        press("Save")
        assert(saved[1].cards[1] and saved[1].cards[1].art == "images/card-001-1.png", "card 1 gets it")
        assert(not saved[1].cards[2], "card 2 does not")
        -- Another tab, the Cards screen not shown when the answer comes.
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        press("Done")
        local function tab(name) while not has(name) do press("More") end press(name) end
        tab("Drops")
        assert(event({type = "picture", card = 1, path = "images/card-001-2.png"}), "it asks for a new drawing")
        show()
        tab("Cards")
        press("001  Card 1")
        press("Save")
        assert(saved[1].cards[1].art == "images/card-001-2.png", "card 1 gets it from another tab")
    end)

    check("40n. a chooser that refuses says why", function()
        start({choose_fails = "no file chooser here"})
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        assert(chosen[#chosen].why == "no file chooser here", "the refusal recorded")
        assert(has("no file chooser here"), "and said at the bar")
        -- A picture that was chosen and could not be taken says why too, and sets nothing.
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        assert(event({type = "picture", card = 1, why = "not a PNG: choose a .png file"}), "it asks for a new drawing")
        show()
        assert(has("not a PNG: choose a .png file"), "the reason is at the bar")
        assert(button_of("The disc's again").color == colors.disabled, "and the card has no picture of its own")
    end)

    check("40o. The disc's again, the see-through turned twice, Small as big", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", cards = {{replace = 1, art = "a.png", thumbnail = "t.png"}}}}})
        press("Old")
        open_picture()
        assert(button_of("Small as big"), "the thumbnail's button")
        press("See-through: no")
        assert(has("See-through: yes"), "turned on")
        press("See-through: yes")
        assert(has("See-through: no"), "and off again")
        press("Small as big")
        assert(not has("Small as big"), "the thumbnail is gone")
        press("The disc's again")
        assert(not has("a.png"), "the art is gone too")
        assert(button_of("The disc's again").color == colors.disabled, "and its buttons are off")
        press("Save")
        local written = saved[1].cards[1] or {}
        assert(written.art == nil and written.thumbnail == nil, "nothing written for it")
        -- With both still there, the one button takes both.
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", cards = {{replace = 1, art = "a.png", thumbnail = "t.png"}}}}})
        press("Old")
        open_picture()
        press("The disc's again")
        assert(not has("a.png") and not has("t.png"), "neither file is left")
    end)

    check("40p. an answer with nothing to do changes nothing", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        event({type = "picture", card = 1, path = "images/card-001-1.png"})
        show()
        assert(not has("images/card-001-1.png"), "nothing was asked: nothing is set")
        press_choose(false)
        event({type = "picture", card = 1})
        show()
        assert(not has("images/card-001-1.png"), "neither a path nor a why: nothing")
    end)

    -- The pictures chosen into the mod's folder and not kept: what was dropped, and where it was.
    local function dropped_paths() local out = {} for i, d in ipairs(dropped) do out[i] = d.path end return out end
    local function open_tab(name) while not has(name) do press("More") end press(name) end

    check("40q. chosen twice then Save: the first is dropped, with the mod's folder", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/two.png"})
        show()
        press("Save")
        assert(#dropped == 1 and dropped[1].path == "images/one.png", "only the first: " .. table.concat(dropped_paths(), ", "))
        assert(dropped[1].folder == "pics", "with the mod's folder: " .. tostring(dropped[1].folder))
        assert(saved[1].cards[1].art == "images/two.png", "the second is the art saved")
    end)

    check("40r. chosen, another tab, chosen again, Save: the first is dropped", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Done")
        open_tab("Drops")
        open_tab("Cards")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/two.png"})
        show()
        press("Save")
        assert(#dropped == 1 and dropped[1].path == "images/one.png", "only the first: " .. table.concat(dropped_paths(), ", "))
        assert(saved[1].cards[1].art == "images/two.png", "the second kept")
    end)

    check("40s. chosen, saved, chosen again, then Back and Discard: only the second", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Save")
        press_choose(false)
        event({type = "picture", card = 1, path = "images/two.png"})
        show()
        press("Back")
        press("Discard")
        assert(#dropped == 1 and dropped[1].path == "images/two.png", "only the second: " .. table.concat(dropped_paths(), ", "))
    end)

    check("40t. chosen then Back and Discard: it is dropped", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Back")
        press("Discard")
        assert(#dropped == 1 and dropped[1].path == "images/one.png", "dropped: " .. table.concat(dropped_paths(), ", "))
        assert(dropped[1].folder == "pics", "with the mod's folder")
    end)

    check("40u. a Save that fails drops nothing", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        for _, how in ipairs({true, "raises"}) do -- refused, or an error on the way
            save_fails = how
            press("Save")
            assert(#saved == 0 and #dropped == 0, tostring(how) .. ": nothing dropped: " .. table.concat(dropped_paths(), ", "))
        end
        save_fails = false
        press("Save")
        assert(#saved == 1 and #dropped == 0, "and the picture is there for the save that works")
    end)

    check("40u2. a thumbnail chosen and saved stays, beside the art", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press_choose(true)
        event({type = "picture", card = 1, path = "images/small.png"})
        show()
        press("Save")
        assert(saved[1].cards[1].art == "images/one.png" and saved[1].cards[1].thumbnail == "images/small.png", "both saved")
        assert(#dropped == 0, "and neither dropped: " .. table.concat(dropped_paths(), ", "))
    end)

    check("40u3. a picture that gets the name of a dropped one is read anew", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        order = {}
        event({type = "picture", card = 1, path = "images/one.png"})
        assert(order[1] == "none" and order[2] == "folder" and folders[#folders] == "pics",
               "what was kept to draw is let go, and the folder said again: " .. table.concat(order, " "))
    end)

    check("40u4. the answer of a mod that was left is not the next mod's", function()
        start({mods = {{name = "Old", folder = "old"}, {name = "Other", folder = "other"}},
               manifests = {old = {name = "Old", cards = {}}, other = {name = "Other", cards = {}}}})
        press("Old")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        press("Back")
        assert(folders[#folders] == nil or order[#order] == "none", "no mod is open for a picture")
        press("Other")
        event({type = "picture", card = 1, path = "images/card-001-1.png"})
        show()
        assert(#dropped == 1 and dropped[1].folder == "old" and dropped[1].path == "images/card-001-1.png",
               "it is taken out of the mod it was for")
        press("001  Card 1")
        open_picture()
        assert(not has("images/card-001-1.png") and button_of("The disc's again").color == colors.disabled, "and not set here")
    end)

    check("40u5. a second Choose while one is open is refused, and the first still counts", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        choose_why = "a file is being chosen already"
        press_choose(true)
        assert(has("a file is being chosen already"), "the second is refused")
        event({type = "picture", card = 1, path = "images/card-001-1.png"})
        show()
        press("Save")
        assert(saved[1].cards[1].art == "images/card-001-1.png" and saved[1].cards[1].thumbnail == nil, "the first is the art")
    end)

    check("40v. chosen, saved, Back: nothing dropped", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Save")
        press("Back")
        assert(#dropped == 0, "nothing dropped: " .. table.concat(dropped_paths(), ", "))
    end)

    check("40w. chosen, saved, The disc's again, Save: that one is dropped", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Save")
        press("The disc's again")
        press("Save")
        assert(#dropped == 1 and dropped[1].path == "images/one.png", "dropped: " .. table.concat(dropped_paths(), ", "))
    end)

    check("40x. after Discard, another mod starts with an empty list", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Back")
        press("Discard")
        dropped = {}
        press("A new mod's name")
        type("Other")
        press("Create")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/two.png"})
        show()
        press("Save")
        assert(#dropped == 0, "nothing of the first mod: " .. table.concat(dropped_paths(), ", "))
    end)

    check("40y. chosen, then the editor closed by request_close and Discard: it is dropped", function()
        start()
        create_mod("Pics")
        press("001  Card 1")
        open_picture()
        press_choose(false)
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        assert(request_close() == false, "it asks first")
        show()
        press("Discard")
        assert(#dropped == 1 and dropped[1].path == "images/one.png", "dropped: " .. table.concat(dropped_paths(), ", "))
    end)
end
-- The cards a mod adds (editor/added_cards.lua, editor/cards.lua): the list's "+  Name" rows, their pages, Save's
-- `added` argument.
local function added_tests()
    local function list(items) return setmetatable(items or {}, {__list = true}) end
    local function last() return saved[#saved] end
    local function saved_added(at) local s = last() return s and s.added and s.added[at or 1] end
    -- The search field or a field the focus is in, emptied.
    local function clear() key("end") for _ = 1, 40 do key("backspace") end end
    -- A mod with an added card of its own in its file, opened.
    local function open_own(entry)
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", cards = {entry}}}})
        press("Old")
    end
    -- A new mod, card 1's more page, and a card made from it.
    local function new_from_card1()
        start()
        create_mod("Added")
        press("001  Card 1")
        press("Effects, frame, text")
        press("New card from it")
    end

    check("51a. a new card from card 1 is listed, shown first, its name in focus, saved as card-1-ii", function()
        new_from_card1()
        assert(has("+  Card 1 II"), "the list has it")
        assert(has("new"), "with the tag new")
        assert(has("Name"), "its first page is shown")
        press("Card 1 II")
        clear()
        type("Mine")
        assert(has("Mine"), "the name typed goes in the name field, which has the focus")
        press("Save")
        local item = saved_added()
        assert(item, "Save is given the added card")
        assert(item.key == "card-1-ii", "its key: " .. tostring(item.key))
        assert(item.copy == 1, "a copy of card 1")
        assert(item.fields.name == "Mine", "its name")
        assert(next(last().cards) == nil, "no changed disc card")
    end)

    check("51b. ATK, level, attribute, a star and the type reach Save in mod.json's words", function()
        new_from_card1()
        press("1000") type("2500")            -- ATK
        press("4") type("7")                 -- Level
        press("Dark") press("Fire")          -- Attribute
        press("Mars") press("Moon")          -- Star 1
        press("Warrior") press("Fiend")      -- Type
        press("Save")
        local f = saved_added().fields
        assert(f.attack == 2500, "ATK: " .. tostring(f.attack))
        assert(f.level == 7, "Level: " .. tostring(f.level))
        assert(f.attribute == "Fire", "Attribute in words: " .. tostring(f.attribute))
        assert(f.type == "Fiend", "Type in words: " .. tostring(f.type))
        assert(f.stars and f.stars[1] == "Moon", "the star in words: " .. tostring(f.stars and f.stars[1]))
        -- Emptied, a number is the base's again, and is not written.
        new_from_card1()
        press("1000")
        type("2500")
        clear()
        key("enter") -- the field has the focus and shows nothing until it is done
        assert(has("1000"), "the base's again")
        press("Save")
        assert(#saved == 1, "saved once: " .. #saved)
        assert(saved_added().fields.attack == nil, "an emptied number is not written")
    end)

    check("51c. Can be won and Opponents turn over, and are written false and true", function()
        new_from_card1()
        press("Frame, text, drops")
        press("Can be won: yes")
        assert(has("Can be won: no"), "Can be won turned over")
        press("Opponents: no")
        assert(has("Opponents: yes"), "Opponents turned over")
        press("Save")
        local f = saved_added().fields
        assert(f.drops == false, "drops false")
        assert(f.opponents == true, "opponents true")
    end)

    check("51d. a file's added card is shown and keeps its other members when one changes", function()
        local effects = list({{when = "summon", action = "boost"}})
        -- 7 is Kuriboh: the stand-in disc has 20 cards
        open_own({copy = 7, id = "ding", name = "Ding", monster_effects = effects})
        assert(has("+  Ding"), "in the list")
        assert(has("added"), "tagged added")
        press("+  Ding")
        press("1000") -- ATK
        type("1500")
        press("Save")
        local item = saved_added()
        assert(item.key == "ding", "its key: " .. tostring(item.key))
        assert(item.copy == 0, "copy 0: the file's own")
        assert(item.fields.attack == 1500, "the ATK: " .. tostring(item.fields.attack))
        assert(item.fields.monster_effects == effects, "the monster_effects as they were")
    end)

    check("51e. Take it out: gone, saved removed; a new one taken out gives nothing", function()
        open_own({copy = 7, id = "ding", name = "Ding"})
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Ding"), "gone from the list")
        press("Save")
        assert(saved_added().removed == true, "saved as removed")
        new_from_card1()
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Card 1 II"), "the new one is gone too")
        press("Save")
        assert(#saved == 0 or saved_added() == nil, "nothing of it is saved")
    end)

    check("51f. an entry of count 5 is locked: the reason is said and no field changes it", function()
        open_own({copy = 7, id = "many", count = 5, name = "Many"})
        press("+  Many")
        assert(has('It makes more than one card ("count")'), "the reason is said")
        assert(not has("Name"), "no name field")
        assert(has("Take it out"), "only Take it out")
        press("Save")
        assert(#saved == 0, "nothing changes")
        -- A copy of no disc card, with no name: its key names it, and it opens without an error.
        open_own({copy = 9999})
        assert(has("+  entry-0"), "the row is named by the key")
        press("+  entry-0")
        assert(has("Its copy is no card of the disc"), "the reason is said")
        assert(has("Take it out"), "and Take it out")
    end)

    check("51g. the search finds an added card by name and key, the disc's as before", function()
        open_own({copy = 58, id = "ding", name = "Ding"})
        press("Search a name or number")
        type("din")
        assert(has("+  Ding"), "by its name")
        clear()
        type("ding")
        assert(has("+  Ding"), "by its key")
        clear()
        type("kuri")
        assert(has("007  Kuriboh"), "the disc's card as before")
    end)

    check("51h. As its base leaves the name alone", function()
        new_from_card1()
        press("Card 1 II")
        clear()
        type("Mine")
        press("1000") type("2500")
        press("As its base")
        assert(has("Mine"), "the name is kept")
    end)

    check("51i. an added card's pages fit at 640x480, 1280x720 and on a phone of 1600x720", function()
        -- The phone's numbers are the A22's, as 40i has them. The pages are opened at unit 1, as a finger's key is not
        -- there to cut the buttons' words, and drawn at each size.
        for _, size in ipairs({{640, 480, 1, 0}, {640, 480, 1, 44}, {1280, 720, 1, 0}, {1280, 720, 1, 44}, {1600, 720, 2, 90}}) do
            local width, height, unit, touch = size[1], size[2], size[3], size[4]
            local where = width .. "x" .. height .. ", touch " .. touch .. ": "
            ui.unit, ui.touch = 1, 0
            new_from_card1()
            -- The units go back whatever happens: a check that fails must not lay out the ones after it.
            local ok, why = pcall(function()
                -- The disc's card 1 first, the same kind as the added one: for each of its pages, the lowest box at the
                -- right of the list. An added card's page may go as low as that, or the window, whichever is lower.
                local disc_lowest = {}
                ui.unit, ui.touch = 1, 0
                press("001  Card 1")
                for _, page in ipairs({"first", "more"}) do
                    ui.unit, ui.touch = 1, 0
                    show()
                    if page == "more" then press("Effects, frame, text") end
                    texts, fills = {}, {}
                    ui.unit, ui.touch = unit, touch
                    draw(width, height)
                    local left, low = width * 2 // 5, 0
                    for _, t in ipairs(texts) do
                        if t.x >= left then low = math.max(low, t.middle + 8 * unit) end
                    end
                    for _, f in ipairs(fills) do
                        if f.x >= left then low = math.max(low, f.y + f.h) end
                    end
                    disc_lowest[page] = low
                end
                -- Back to the first page (a row shows its card's first page), and to the added card.
                ui.unit, ui.touch = 1, 0
                show()
                press("001  Card 1")
                press("+  Card 1 II")
                for _, page in ipairs({"first", "more"}) do
                    ui.unit, ui.touch = 1, 0
                    show()
                    if page == "more" then press("Frame, text, drops") end
                    texts, fills = {}, {}
                    ui.unit, ui.touch = unit, touch
                    draw(width, height)
                    local left, boxes, seen = width * 2 // 5, {}, {}
                    local top = has("Search a name or number")
                    local top_y = top and top.middle or 0
                    local lowest = math.max(disc_lowest[page] or 0, height)
                    local function box(what, x, y, w, h)
                        assert(x >= left and x + w <= width + 1, where .. what .. " is outside the pane")
                        assert(y >= 0, where .. what .. " is above the window")
                        assert(y + h <= lowest + 1,
                               where .. what .. " goes lower than the disc's page: " .. (y + h) .. " past " .. lowest)
                        for _, b in ipairs(boxes) do
                            assert(x >= b.x + b.w or b.x >= x + w or y >= b.y + b.h or b.y >= y + h,
                                   where .. what .. " is over " .. b.what)
                        end
                        boxes[#boxes + 1] = {what = what, x = x, y = y, w = w, h = h}
                    end
                    -- Every text of the pane, and every button as its whole box: none over another, none outside.
                    for _, t in ipairs(texts) do
                        if t.x >= left and t.middle >= top_y then
                            local b
                            for _, f in ipairs(fills) do
                                if f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then b = f end
                            end
                            if b and not seen[b] then
                                seen[b] = true
                                box(t.text .. "'s button", b.x, b.y, b.w, b.h)
                            elseif not b then
                                box(t.text, t.x, t.middle - 8 * unit, ui.text_width(t.text), 16 * unit)
                            end
                        end
                    end
                end
            end)
            ui.unit, ui.touch = 1, 0
            if not ok then error(why, 0) end
        end
    end)

    check("51j. the disc's card's pages know nothing of an added card", function()
        open_own({copy = 7, id = "ding", name = "Ding"})
        press("001  Card 1")
        press("Effects, frame, text")
        press("The disc's")
        assert(pictures[1] and pictures[1].source == "1", "the disc's own picture")
        press("Done") -- back to the page with Effects, Picture, Password
        press("Done") -- and to the first page, where the name's reset is
        assert(has("As on the disc"), "the disc card's reset")
        assert(not has("As its base"), "not the added card's")
    end)

    -- The nth text `text`, pressed: two buttons may share a word (Choose...).
    local function press_at(n, text)
        local count, found = 0, nil
        for _, t in ipairs(texts) do
            if t.text == text then
                count = count + 1
                if count == n then found = t end
            end
        end
        assert(found, "no " .. n .. "th text to press: " .. tostring(text))
        event({type = "down", x = found.x, y = found.middle, button = 1})
        event({type = "up", x = found.x, y = found.middle, button = 1})
        show()
    end

    check("51k. a search that shows another row shuts the open pane", function()
        open_own({copy = 7, id = "ding", name = "Ding"})
        local search_now = ""
        local function set_search(text)
            press(search_now == "" and "Search a name or number" or search_now)
            clear()
            search_now = text
            if text ~= "" then type(text) end
        end
        -- A disc card's Picture page open, and a search only the added card matches.
        press("001  Card 1")
        press("Effects, frame, text")
        press("The disc's")
        assert(has("Battle and Library"), "the disc card's picture page is open")
        set_search("din")
        assert(has("As its base"), "the added card's first page is shown")
        assert(not has("Battle and Library"), "the pane is shut")
        -- The same with the type's list open.
        set_search("")
        press("001  Card 1")
        press(after("Type")) -- the type's own button, as check 4 presses it
        assert(has("Cancel"), "the type's list is open")
        set_search("din")
        assert(has("As its base"), "the added card's first page is shown again")
        assert(not has("Cancel"), "the list is shut")
        -- A search that leaves the same row keeps the page open.
        set_search("")
        press("001  Card 1")
        press("Effects, frame, text")
        press("The disc's")
        set_search("card")
        assert(has("Battle and Library"), "the same row keeps the page open")
    end)

    check("51l. an added card's Picture page: its base's, then its own, and the file kept", function()
        new_from_card1()
        press("Frame, text, drops")
        press("Picture: its base's")
        assert(pictures[1] and pictures[1].source == "1" and not pictures[1].small,
               "the base's big one: " .. tostring(pictures[1] and pictures[1].source))
        assert(pictures[2] and pictures[2].source == "1" and pictures[2].small, "the base's small one")
        local said = 0
        for _, t in ipairs(texts) do said = said + (t.text == "Its base's" and 1 or 0) end
        assert(said == 2, "said twice: " .. said)
        assert(has("Its base's again"), "the button says it is its base's")
        -- The chooser is asked for the card by its key, and its answer sets the art.
        press("Choose...")
        assert(chosen[1] and chosen[1].card == "card-1-ii", "the chooser with the key: " .. tostring(chosen[1] and chosen[1].card))
        local path = "images/new-card-1-ii-1.png"
        event({type = "picture", card = "card-1-ii", path = path})
        show()
        assert(pictures[1] and pictures[1].source == path, "the page shows the file: " .. tostring(pictures[1] and pictures[1].source))
        -- An art alone serves the small picture too: both lines say its file.
        local big, small_pic = pictures[#pictures - 1], pictures[#pictures]
        assert(big and big.source == path and not big.small, "the big one is the art: " .. tostring(big and big.source))
        assert(small_pic and small_pic.source == path and small_pic.small, "the small one too: " .. tostring(small_pic and small_pic.source))
        local named_count = 0
        for _, t in ipairs(texts) do named_count = named_count + (t.text:sub(1, 10) == path:sub(1, 10) and 1 or 0) end
        assert(named_count == 2, "the file's name is on the page twice: " .. named_count)
        press("Save")
        assert(saved_added().fields.art == path, "saved as art: " .. tostring(saved_added().fields.art))
        for _, d in ipairs(dropped) do assert(d.path ~= path, "the file is not dropped: " .. d.path) end
        -- The small one, with the thumbnail.
        press("Done") -- back to the second page, where the picture's button is
        assert(has("Picture: the mod's"), "the button says the mod's now")
        press("Picture: the mod's")
        press_at(2, "Choose...")
        assert(chosen[2] and chosen[2].card == "card-1-ii", "the chooser for the small one too")
        local small_path = "images/new-card-1-ii-small.png"
        event({type = "picture", card = "card-1-ii", path = small_path})
        show()
        press("Save")
        assert(saved_added().fields.thumbnail == small_path,
               "saved as thumbnail: " .. tostring(saved_added().fields.thumbnail))
        for _, d in ipairs(dropped) do assert(d.path ~= small_path, "the small file is not dropped: " .. d.path) end
        -- See-through, turned on.
        press("See-through: no")
        press("Save")
        assert(saved_added().fields.art_transparent == true, "see-through saved as true")
        -- Its base's again: all three go, and the files are dropped by the Save after.
        press("Its base's again")
        press("Save")
        local names = {}
        for _, d in ipairs(dropped) do names[d.path] = true end
        assert(names[path] and names[small_path], "both files are dropped by the Save after")
        local f = saved_added().fields
        assert(f.art == nil and f.thumbnail == nil and f.art_transparent == nil, "all three are taken out")
    end)

    check("51m. a picture's answer after the card was taken out, or for an added card while another is shown", function()
        new_from_card1()
        press("Frame, text, drops")
        press("Picture: its base's")
        press("Choose...")
        press("Done")
        press("Take it out")
        event({type = "picture", card = "card-1-ii", path = "images/gone.png"})
        show()
        local drop = dropped[#dropped]
        assert(drop and drop.path == "images/gone.png", "the file is dropped")
        assert(drop.folder == "added", "in the mod's folder: " .. tostring(drop.folder))
        -- The answer for an added card goes to it, not to the disc card shown by now.
        new_from_card1()
        press("Frame, text, drops")
        press("Picture: its base's")
        press("Choose...")
        press("001  Card 1")
        event({type = "picture", card = 1, path = "images/other.png"})
        show()
        press("+  Card 1 II")
        press("Frame, text, drops")
        assert(has("Picture: the mod's"), "the added card has the picture")
        press("001  Card 1")
        press("Effects, frame, text")
        assert(has("The disc's"), "the disc card has none of it")
    end)

    check("51n. a base the mod gives a picture: the added copy of it shows that one", function()
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", cards = {
            {replace = 7, art = "a.png"}, {copy = 7, id = "ding", name = "Ding"}}}}})
        press("Old")
        press("+  Ding")
        press("Frame, text, drops")
        press("Picture: its base's")
        assert(pictures[1] and pictures[1].source == "a.png",
               "the base's picture as the mod has it: " .. tostring(pictures[1] and pictures[1].source))
    end)

    check("51o. an added card's values are its base as the mod has it, not the disc's", function()
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", cards = {
            {replace = 7, attack = 999, frame = "Magic", tags = list({"god"})},
            {copy = 7, id = "ding", name = "Ding"}}}}})
        press("Old")
        press("+  Ding")
        assert(after("ATK") == "999", "the ATK is the mod's base's: " .. tostring(after("ATK")))
        press("Frame, text, drops")
        assert(after("Frame") == "Green (magic)", "the frame is the mod's base's: " .. tostring(after("Frame")))
        assert(after("Tags") == "god", "and its tags: " .. tostring(after("Tags")))
        press("Done")
        press(after("DEF"))
        clear()
        type("800")
        press("Save")
        local f = saved_added().fields
        assert(f.defense == 800, "the DEF saved: " .. tostring(f.defense))
        assert(f.attack == nil, "and no ATK: " .. tostring(f.attack))
        assert(f.frame == nil, "nor a frame: " .. tostring(f.frame))
        assert(f.tags == nil, "nor tags: " .. tostring(f.tags))
        press("007  Kuriboh")
        press(after("ATK"))
        clear()
        type("1240")
        press("+  Ding")
        assert(after("ATK") == "1240", "the ATK follows the mod's card 7: " .. tostring(after("ATK")))
    end)
end

-- The mod's own cards in an opponent's drops and deck (editor/drops.lua, editor/project.lua): their rows, the
-- file's names for them, and what shares them.
local function naming_tests()
    -- A mod (id "mod") with one own card, a copy of Kuriboh (7), opened.
    local function open_own(extra)
        local entry = {copy = 7, id = "ding", name = "Ding"}
        for key, value in pairs(extra or {}) do entry[key] = value end
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {entry}}}})
        press("Old")
    end
    local function clear()
        key("end")
        for _ = 1, 40 do key("backspace") end
    end
    -- The drops edit of Simon Muran's S/A-POW that the nth Save wrote.
    local function saved_body(at)
        local s = saved[at or #saved]
        return s and s.drops[1] and s.drops[1].pow
    end

    check("52a. Add a card lists the own card first, finds it by its name, and not by 723", function()
        open_own()
        press("Drops")
        press("Add a card")
        local ding, disc = has("+  Ding"), has("001  Card 1")
        assert(ding, "the own card is listed with nothing typed")
        assert(disc and ding.middle < disc.middle, "and above the disc's cards")
        press("A name or number")
        type("din")
        assert(has("+  Ding"), "part of its name finds it")
        clear()
        type("723")
        assert(not has("+  Ding"), "its number does not find it")
    end)

    check("52b. an own card's weight is saved under its file name, and a second Save writes nothing", function()
        open_own()
        press("Drops")
        press("Add a card")
        press("+  Ding")
        type("40")
        key("enter")
        assert(has_part("40  2.0%"), "the pool shows it with its chance")
        press("Save")
        local body = saved_body()
        assert(body and body["mod:ding:1"] == 40, "written as mod:ding:1: " .. tostring(body and body["mod:ding:1"]))
        for card in pairs(body) do
            assert(math.type(card) ~= "integer" or card <= 722, "no disc number above 722: " .. tostring(card))
        end
        press("Save")
        assert(#saved == 1, "a second Save with nothing changed writes nothing")
    end)

    check("52f. an entry of count 2 is never offered by Add a card", function()
        open_own({count = 2})
        press("Drops")
        press("Add a card")
        assert(not has("+  Ding"), "not with nothing typed")
        press("A name or number")
        type("din")
        assert(not has("+  Ding"), "nor by its name")
    end)

    check("52c. a drops entry naming mod:ding:1 opens with it in the pool, and the rest stay unknown", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   drops = {["Simon Muran"] = {pow = {["mod:ding:1"] = 500, ["mod:ding"] = 100,
                                                                   ["other:card:1"] = 100, ["mod:ding:2"] = 100,
                                                                   ["1"] = 100}}}}}})
        press("Old")
        press("Drops")
        assert(has("+  Ding"), "the own card is in the pool")
        assert(has_part("500  24.4%"), "its weight's chance is shown: " .. tostring(after("+  Ding")))
        assert(not has_part("unknown"), "not as an unknown card")
        press("001  Card 1")
        press("100") -- the weight field's text: a row chosen is not the field entered
        clear()
        type("300")
        key("enter")
        press("Save")
        local body = saved_body()
        for _, name in ipairs({"mod:ding", "other:card:1", "mod:ding:2"}) do
            assert(body and body[name] ~= nil, "still written: " .. name)
        end
    end)

    check("52d. Take it out is refused while a pool names it, and goes after it is taken out of the pool", function()
        open_own()
        press("Drops")
        press("Add a card")
        press("+  Ding")
        type("40")
        key("enter")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in the S/A-POW of Simon Muran"), "the message: " .. tostring(texts[#texts] and texts[#texts].text))
        press("Drops")
        press("+  Ding")
        press("Take out")
        assert(not has("+  Ding"), "gone from the pool")
        press("Save")
        local body = saved_body()
        assert(body == nil or body["mod:ding:1"] == nil, "and not written")
    end)

    check("52e. shared by 2 is on the base's row of the drops, not of the decks unless Opponents is yes", function()
        -- The own card copies card 1, which Simon Muran's S/A-POW and deck both hold.
        open_own({copy = 1})
        press("Drops")
        assert(has("001  Card 1"), "the base's row is in the drops")
        assert(has_part(", shared by 2"), "and says it")
        press("Decks")
        assert(has("001  Card 1"), "the deck has the base")
        assert(not has_part(", shared by 2"), "not shared there while it has no opponents")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Opponents: no")
        assert(has("Opponents: yes"), "turned over")
        press("Decks")
        assert(has_part(", shared by 2"), "now a deck names it too")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Can be won: yes")
        assert(has("Can be won: no"), "Can be won turned off")
        press("Drops")
        assert(not has_part(", shared by 2"), "and with Can be won no, nothing shares it")
        assert(has("001  Card 1"), "the base's row is still there")
    end)

    check("52g. a deck of 13 disc cards and the own card is taken, with no warning about 14 cards", function()
        open_own({opponents = true})
        press("Decks")
        press("Teana")
        assert(has("The game keeps the old deck under 14 cards."), "10 cards: the warning")
        give(20, 100)
        give(21, 100)
        give(22, 100)
        assert(has("The game keeps the old deck under 14 cards."), "13: still")
        press("Add a card")
        press("+  Ding")
        type("100")
        key("enter")
        assert(not has("The game keeps the old deck under 14 cards."), "with the own card, 14: no warning")
        assert(has("+  Ding"), "and the own card is in the deck's list")
    end)

    check("52h. the Drops tab's own-card row fits at 640x480, 1280x720 and 1600x720 with touch 90", function()
        -- The longest name a card can have (the name field's 40), a base row marked changed with its weight, its
        -- chance and ", shared by 3" (two other own cards copy the same base).
        local long = string.rep("W", 40)
        for _, size in ipairs({{640, 480, 1, 90}, {1280, 720, 1, 90}, {1600, 720, 2, 90}}) do
            local width, height, unit, touch = size[1], size[2], size[3], size[4]
            local where = width .. "x" .. height .. ", touch " .. touch .. ": "
            ui.unit, ui.touch = 1, 0
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old",
                                       cards = {{copy = 7, id = "ding", name = long}, {copy = 7, id = "b", name = "B"},
                                                {copy = 7, id = "c", name = "C"}},
                                       drops = {["Simon Muran"] = {pow = {["mod:ding:1"] = 500, ["7"] = 300}}}}}})
            press("Old")
            press("Drops")
            press("+  " .. long)
            press("500") -- the weight field's text
            clear()
            type("600")
            key("enter")
            press("007  Kuriboh")
            press("300")
            clear()
            type("400")
            key("enter")
            assert(has_part("shared by 4"), "the base's row says it: it and three copies")
            assert(has_part("changed"), "and that it is changed")
            local ok, why = pcall(function()
                texts, fills = {}, {}
                ui.unit, ui.touch = unit, touch
                draw(width, height)
                for _, t in ipairs(texts) do
                    local room = width - t.x
                    for _, f in ipairs(fills) do
                        -- A fill one unit wide is a focused field's caret, not the text's container.
                        if f.w > ui.unit and f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then
                            room = f.x + f.w - t.x
                        end
                    end
                    assert(t.x >= 0, where .. "a text starts left of the window")
                    assert(ui.text_width(t.text) <= room + 1,
                           where .. '"' .. t.text .. '" is wider than its room: ' .. ui.text_width(t.text) .. " past " .. room)
                end
            end)
            ui.unit, ui.touch = 1, 0
            if not ok then error(why, 0) end
        end
    end)

    -- A mod with "ding" (a copy of 7) and other entries around it, opened on the Cards tab with "ding" shown.
    local function open_used(manifest)
        local old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}}}
        for key, value in pairs(manifest or {}) do old[key] = value end
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = old}})
        press("Old")
        press("+  Ding")
        press("Frame, text, drops")
    end

    check("52i. Take it out is refused with the place, and the card stays, while another card or section names it", function()
        -- (1) another entry is its variant
        open_used({cards = {{copy = 7, id = "ding", name = "Ding"},
                            {copy = "mod:ding", id = "shiny", name = "Shiny", variant_permille = 500}}})
        press("Take it out")
        assert(starts("Still in the card Shiny"), "the variant's name: " .. tostring(starts("Still")))
        assert(has("+  Ding"), "and the card is still listed")
        -- (2) a fusion that names it is told as the fusion itself
        open_used({fusions = {{with = {"mod:ding:1", 5}, result = 9}}})
        press("Take it out")
        assert(has_part("Still in a fusion with Card 5"), "the fusion is named: " .. tostring(starts("Still")))
        assert(has("+  Ding"), "and the card is still listed")
        -- (2b) a section the editor only keeps names it
        open_used({my_notes = {"mod:ding:1"}})
        press("Take it out")
        assert(has_part('mod.json\'s "my_notes"'), "the section is named: " .. tostring(starts("Still")))
        assert(has("+  Ding"), "and the card is still listed")
        -- (3) a fixed deck names it
        local fixed = {fixed = true}
        for i = 1, 39 do fixed[i] = 1 end
        fixed["mod:ding:1"] = 1
        open_used({decks = {["Simon Muran"] = fixed}})
        press("Take it out")
        assert(starts("Still in the deck of Simon Muran"), "the fixed deck: " .. tostring(starts("Still")))
        assert(has("+  Ding"), "and the card is still listed")
        -- Allowed: no one names this one, while another own card is named
        open_used({cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 7, id = "other", name = "Other"}},
                   fusions = {{with = {"mod:other:1", 5}, result = 9}}})
        press("Take it out")
        assert(not has("+  Ding"), "a card no one names goes")
        -- Allowed: only mod:ding-2:1 is named, not mod:ding:1
        open_used({cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 7, id = "ding-2", name = "Other"}},
                   fusions = {{with = {"mod:ding-2:1", 5}, result = 9}}})
        press("Take it out")
        assert(not has("+  Ding"), "another key that begins alike is not it")
    end)

    check("52j. once its variant is taken out and saved, the card can be taken out", function()
        open_used({cards = {{copy = 7, id = "ding", name = "Ding"},
                            {copy = "mod:ding", id = "shiny", name = "Shiny", variant_permille = 500}}})
        press("Take it out")
        assert(starts("Still in the card Shiny"), "refused first: " .. tostring(starts("Still")))
        press("+  Shiny")
        press("Take it out")
        press("Save")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Ding"), "now it goes")
        press("Save")
        local s = saved[#saved]
        assert(s.added and s.added[1] and s.added[1].removed == true, "saved as removed")
    end)

    check("52k. a drops entry naming mod:ding:2 keeps a card of count 2, and it goes when nothing names it", function()
        local entry = {copy = 7, id = "ding", name = "Ding", count = 2}
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {entry},
                                   drops = {["Simon Muran"] = {pow = {["mod:ding:2"] = 500}}}}}})
        press("Old")
        press("+  Ding")
        press("Take it out") -- a card of count 2 is only shown: no page to open
        assert(starts('Still in mod.json\'s "drops"'), "kept: " .. tostring(starts("Still")))
        assert(has("+  Ding"), "and the card is still listed")
        press("Drops")
        assert(not has("+  Ding"), "a card of count 2 is no row of the Drops tab")
        -- The same mod without the drops: nothing names it, so it goes.
        open_own({count = 2})
        press("+  Ding")
        press("Take it out")
        assert(not has("+  Ding"), "nothing names it: it goes")
    end)

    check("53a. Fusions: a rule with the own card is added, and one making it", function()
        open_own()
        press("Fusions")
        press("First card")
        local ding, disc = has("+  Ding"), has("001  Card 1")
        assert(ding, "the own card is listed with nothing typed")
        assert(disc and ding.middle < disc.middle, "and above the disc's cards")
        press("A name or number")
        type("din")
        assert(has("+  Ding"), "part of its name finds it")
        press("+  Ding")
        pick("Second card", 5)
        pick("Result card", 9)
        press("Add fusion")
        press("Save")
        local rules = saved[#saved].fusions
        assert(rules and #rules == 1, "one rule written")
        local rule = rules[1]
        assert((rule.with[1] == 5 and rule.with[2] == 723) or (rule.with[1] == 723 and rule.with[2] == 5), "the pair")
        assert(rule.result == 9, "its result")
        local own = saved[#saved].own
        assert(own and own[723] == "mod:ding:1", "the own card named by Save's last argument")
        -- A rule making the own card.
        pick("First card", 1)
        pick("Second card", 2)
        press("Result card")
        press("A name or number")
        type("din")
        press("+  Ding")
        press("Add fusion")
        press("Save")
        local made = saved[#saved].fusions
        assert(made and #made == 1 and made[1].result == 723, "the own card as the result")
    end)

    check("53b. a file's fusion naming the own card opens in the table, found by its name, and taken away is not written", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   fusions = {{with = {"mod:ding:1", 5}, result = 9}}}}})
        press("Old")
        press("Fusions")
        assert(has("005  Card 5 + Ding"), "the rule is in the table: " .. tostring(has("005  Card 5 + Ding")))
        press("Card name or number")
        type("ding")
        assert(has("005  Card 5 + Ding"), "found by the own card's name")
        press("005  Card 5 + Ding")
        press("As its base")
        assert(not has("005  Card 5 + Ding"), "the row is gone")
        press("Save")
        local rules = saved[#saved] and saved[#saved].fusions or {}
        assert(#rules == 1, "one edit: " .. #rules)
        assert(rules[1].drop == true and rules[1].with[1] == 5 and rules[1].with[2] == 723, "the drop of 5 and 723")
        local count = #saved
        press("Save")
        assert(#saved == count, "a second Save writes nothing")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Ding"), "the card can be taken out then")
    end)

    check("53c. a rule with another mod's card, or with mod:ding, is left untouched and shown with no name", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   fusions = {{with = {"other:card:1", 5}, result = 9}, {with = {"mod:ding", 6}, result = 9}}}}})
        press("Old")
        press("Fusions")
        for _, t in ipairs(texts) do
            assert(not t.text:find("other:card", 1, true) and not t.text:find("mod:ding", 1, true),
                   "no name is made for a card it does not know: " .. t.text)
        end
        press("Save")
        assert(#saved == 0, "nothing changed: the rules are left as they are")
    end)

    check("53d. the line on the base's fusions is shown for an own card picked, and not for a disc card", function()
        open_own()
        press("Fusions")
        press("First card")
        press("A name or number")
        type("din")
        press("+  Ding")
        assert(starts("It also makes the fusions of Kuriboh"), "the own card's base: " .. tostring(starts("It also")))
        press("First card")
        press("A name or number")
        type("card 5")
        press("005  Card 5")
        assert(not starts("It also makes the fusions of"), "not for a disc card")
    end)

    check("53f. the Fusions search finds a rule by a disc card's number and by a name with 5, not by a number only", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 7, id = "five", name = "Five"},
                                            {copy = 7, id = "zeta", name = "Zeta"}}}}})
        press("Old")
        press("Fusions")
        pick("First card", 5)
        pick("Second card", 1)
        pick("Result card", 2)
        press("Add fusion")
        pick("First card", 20)
        pick("Second card", 21)
        pick("Result card", 22)
        press("Add fusion")
        press("First card")
        press("A name or number")
        type("five")
        press("+  Five")
        pick("Second card", 1)
        pick("Result card", 2)
        press("Add fusion")
        press("First card")
        press("A name or number")
        type("zeta")
        press("+  Zeta")   -- 725: a 5 in its number, none in its row
        pick("Second card", 1)
        pick("Result card", 2)
        press("Add fusion")
        press("Card name or number")
        type("5")
        -- The stand-in's fusions with a 5 (none), and one of these rules': Card 5, the only name with a 5
        -- (Five has no 5; 725 only its number).
        local expected = 0
        for _, row in ipairs(disc_fusions) do
            if row[1] == 5 or row[2] == 5 or row[3] == 5 then expected = expected + 1 end
        end
        expected = expected + 1
        local found = 0
        for _, t in ipairs(texts) do if t.text:find(" + ", 1, true) then found = found + 1 end end
        assert(found == expected, "the rows with a 5: " .. found .. ", of " .. expected)
        local row = starts("001  Card 1 + ")
        assert(row and row.text:find("Card 5", 1, true), "the row with Card 5: " .. tostring(row and row.text))
        assert(not has("001  Card 1 + Five"), "Five not: no 5 in its name")
        assert(not has("001  Card 1 + Zeta"), "Zeta not: its 725 is in no row's text")
        assert(not has("020  Card 20 + Card 21"), "nor 20 + 21")
    end)

    check("53g. a card only the result of a fusion is kept, and goes once the rule is put as on the disc", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   fusions = {{with = {1, 5}, result = "mod:ding:1"}}}}})
        press("Old")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in a fusion that makes it"), "kept: " .. tostring(starts("Still")))
        assert(has("+  Ding"), "and the card is still listed")
        press("Fusions")
        assert(has("001  Card 1 + Card 5"), "the rule is in the table")
        press("001  Card 1 + Card 5")
        press("As on the disc")
        assert(not has("001  Card 1 + Card 5"), "the rule is gone")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Ding"), "now the card goes")
    end)

    check("53h. Take out forbids an own card's pair: the row stays as never, and As on the disc drops it", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   fusions = {{with = {"mod:ding:1", 5}, result = 9}}}}})
        press("Old")
        press("Fusions")
        press("005  Card 5 + Ding")
        press("Take out")
        assert(has("005  Card 5 + Ding"), "the row stays")
        assert(has_part("never"), "says never: " .. tostring(after("005  Card 5 + Ding")))
        press("Save")
        local rule = (saved[#saved] and saved[#saved].fusions or {})[1]
        assert(rule and rule.result == nil and not rule.drop and rule.with[1] == 5 and rule.with[2] == 723,
               "the pair forbidden: " .. tostring(rule))
        assert(#(saved[#saved].fusions) == 1, "one edit")
        local count = #saved
        press("Save")
        assert(#saved == count, "a second Save writes nothing")
        assert(has("005  Card 5 + Ding") and has_part("never"), "the row still says never after the Save")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in a fusion with"), "still refused: " .. tostring(starts("Still")))
        press("Fusions")
        press("005  Card 5 + Ding")
        press("As its base")
        press("Save")
        rule = (saved[#saved] and saved[#saved].fusions or {})[1]
        assert(rule and rule.drop == true, "the drop: " .. tostring(rule))
        count = #saved
        press("Save")
        assert(#saved == count, "a second Save writes nothing")
    end)

    check("53i. a rule with an own card added and taken out is written with no result, or not at all put as on the disc", function()
        open_own()
        press("Fusions")
        press("First card")
        press("A name or number")
        type("din")
        press("+  Ding")
        pick("Second card", 5)
        pick("Result card", 9)
        press("Add fusion")
        assert(has("005  Card 5 + Ding"), "the rule is in the table")
        press("005  Card 5 + Ding")
        press("Take out")
        press("Save")
        local rules = saved[#saved] and saved[#saved].fusions or {}
        assert(#rules == 1 and rules[1].result == nil and not rules[1].drop, "one edit with no result: " .. tostring(rules[1]))
        assert(has("005  Card 5 + Ding") and has_part("never"), "the row stays as never")
        local count = #saved
        press("Save")
        assert(#saved == count, "a second Save writes nothing")
        -- The same rule put as on the disc before a Save: no edit.
        open_own()
        press("Fusions")
        press("First card")
        press("A name or number")
        type("din")
        press("+  Ding")
        pick("Second card", 5)
        pick("Result card", 9)
        press("Add fusion")
        press("005  Card 5 + Ding")
        press("As its base")
        press("Save")
        assert(#saved == 0 or next(saved[#saved].fusions or {}) == nil, "no edit")
    end)

    check("53j. a rule put as on the disc and the card taken out in one Save: the drop, and the own card still named", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   fusions = {{with = {"mod:ding:1", 5}, result = 9}}}}})
        press("Old")
        press("Fusions")
        assert(has("005  Card 5 + Ding"), "the file's rule is in the table")
        press("005  Card 5 + Ding")
        press("As its base")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not starts("Still in"), "not kept by the rule any more")
        press("Save")
        local s = saved[#saved]
        local rule = (s and s.fusions or {})[1]
        assert(rule and rule.drop == true, "the drop is there: " .. tostring(rule))
        assert(s and s.own and s.own[723], "the last argument still has 723: " .. tostring(s and s.own and s.own[723]))
    end)

    check("53k. a row with an own card says As its base, its never row has the hint, and the longest name fits", function()
        local long = string.rep("W", 40)
        -- Every text drawn fits its room, at a phone's size.
        local function fits()
            for _, t in ipairs(texts) do
                local room = 1600 - t.x
                for _, f in ipairs(fills) do
                    -- A fill one unit wide is a focused field's caret, not the text's container.
                    if f.w > ui.unit and f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then
                        room = f.x + f.w - t.x
                    end
                end
                assert(t.x >= 0, "a text starts left of the window")
                assert(ui.text_width(t.text) <= room + 1,
                       '"' .. t.text .. '" is wider than its room: ' .. ui.text_width(t.text) .. " past " .. room)
            end
        end
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 7, id = "other", name = long},
                                            {copy = 7, id = "third", name = "Third"}},
                                   fusions = {{with = {723, 5}, result = 9}, {with = {725, 724}, result = 9}}}}})
        press("Old")
        press("Fusions")
        press("005  Card 5 + Ding")
        assert(has("As its base"), "the own pair's row: As its base")
        assert(not has("As on the disc"), "and no As on the disc")
        press("001  Card 1 + Card 2")
        assert(has("As on the disc"), "a disc pair's row: As on the disc")
        assert(not has("As its base"), "and no As its base")
        press("005  Card 5 + Ding")
        press("Take out")
        assert(has_part("Never: not even its base's fusion"), "the never row's hint: " .. tostring(starts("Never")))
        -- Drawn as a phone draws it: the button and the hint fit their rooms.
        texts, fills = {}, {}
        ui.unit, ui.touch = 2, 90
        draw(1600, 720)
        assert(has("As its base"), "As its base at 1600x720")
        assert(has_part("Never: not even its base's fusion"), "the hint too")
        fits()
        ui.unit, ui.touch = 1, 0
        show()
        -- The refusal of a card in a fusion with the longest name, at the same size.
        press("Cards")
        press("+  Third")
        press("Frame, text, drops")
        press("Take it out")
        assert(has_part("Still in a fusion with " .. long), "the refusal names it: " .. tostring(starts("Still")))
        texts, fills = {}, {}
        ui.unit, ui.touch = 2, 90
        draw(1600, 720)
        assert(has_part("Still in a fusion with WWWW"), "what holds it, and the name's beginning")
        fits()
        ui.unit, ui.touch = 1, 0
    end)

    check("53l. the wide Fusions screen: an own pair's row, its never hint, and the list under it", function()
        for _, size in ipairs({{960, 720}, {1280, 720}}) do
            local width, height = size[1], size[2]
            local where = width .. "x" .. height .. ": "
            ui.unit, ui.touch = 1, 0
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                       fusions = {{with = {723, 5}, result = 9}}}}})
            press("Old")
            press("Fusions")
            draw(width, height)
            press("005  Card 5 + Ding")
            assert(has("As its base"), where .. "the own pair's row: As its base")
            press("Take out")
            draw(width, height)
            local hint = has_part("Never: not even its base's fusion")
            assert(hint, where .. "the never hint is on the screen")
            local first = has("001  Card 1 + Card 2")
            assert(first and hint.middle < first.middle, where .. "the list's first row is still under it")
            -- Only the screen's own texts: the tabs' row above is not its.
            local below = has("Search").middle
            for _, t in ipairs(texts) do
                if t.middle > below then
                    local room = width - t.x
                    for _, f in ipairs(fills) do
                        -- A fill one unit wide is a focused field's caret, not the text's container.
                        if f.w > ui.unit and f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then
                            room = f.x + f.w - t.x
                        end
                    end
                    assert(ui.text_width(t.text) <= room + 1,
                           where .. '"' .. t.text .. '" is wider than its room: ' .. ui.text_width(t.text) .. " past " .. room)
                end
            end
        end
        ui.unit, ui.touch = 1, 0
    end)

    check("53m. the short Fusions screen: the picker opened, cancelled and opened again keeps its columns", function()
        for _, size in ipairs({{1600, 720, 3, 135}, {2400, 1080, 3, 135}}) do
            local width, height, unit, touch = size[1], size[2], size[3], size[4]
            local where = width .. "x" .. height .. ", touch " .. touch .. ": "
            ui.unit, ui.touch = 1, 0
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}}}}})
            press("Old")
            press("Fusions")
            phone(function(press)
                local function columns()
                    assert(has("First card") and has("Second card") and has("Result card"), where .. "the three cards")
                    assert(has("Add fusion") and has("Take out"), where .. "the buttons below them")
                end
                columns()
                press("First card")
                assert(has("Cancel") and has("A name or number"), where .. "the picker")
                press("Cancel")
                columns()
                press("First card")
                press("A name or number")
                type("din")
                press("+  Ding") -- a press draws at this size
                columns()
                local line = starts("Ding + ")
                assert(line, where .. "the picked line names it: " .. tostring(line and line.text))
                -- Only the screen's own texts: the tabs' row above is not its.
                local below = has("First card").middle
                for _, t in ipairs(texts) do
                    if t.middle > below then
                        local room = width - t.x
                        for _, f in ipairs(fills) do
                            -- A fill one unit wide is a focused field's caret, not the text's container.
                            if f.w > ui.unit and f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then
                                room = f.x + f.w - t.x
                            end
                        end
                        assert(ui.text_width(t.text) <= room + 1,
                               where .. '"' .. t.text .. '" is wider than its room: ' .. ui.text_width(t.text) .. " past " .. room)
                    end
                end
            end, width, height, unit, touch)
        end
        ui.unit, ui.touch = 1, 0
    end)

    check("54a. Equips: the own monster is found by the picker and added to an equip, saved with its name", function()
        open_own()
        press("Equips")
        press("004  Card 4")
        press("Add a monster")
        assert(has("+  Ding"), "the own monster is listed with nothing typed")
        press("A name or number")
        type("din")
        assert(has("+  Ding"), "part of its name finds it")
        press("+  Ding")
        press("Save")
        local entries = saved[#saved].equips
        assert(entries and #entries == 1 and entries[1].card == 4, "one entry of the equip")
        assert(entries[1].add and #entries[1].add == 1 and entries[1].add[1] == 723, "the own monster added")
        local own = saved[#saved].own
        assert(own and own[723] == "mod:ding:1", "the own card named by Save's last argument")
    end)

    check("54b. an own Equip stands before the disc's with its hint, and its entry's card is its id", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 4, id = "wand", name = "Wand"}}}}})
        press("Old")
        press("Equips")
        local wand, disc = has("+  Wand"), has("004  Card 4")
        assert(wand, "the own equip is listed")
        assert(disc and wand.middle < disc.middle, "before the disc's equips")
        press("004  Card 4")
        assert(not starts("It also fits what"), "no hint for a disc equip")
        press("+  Wand")
        assert(starts("It also fits what"), "the own equip's hint: " .. tostring((starts("It also"))))
        press("Add a monster")
        press("A name or number")
        type("card 6")
        press("006  Card 6")
        press("Save")
        local entries = saved[#saved].equips
        assert(entries and #entries == 1 and entries[1].card == 724, "the entry's card is its id")
    end)

    check("54g. on a phone's screen Equips and Duelists fit", function()
        -- What `look` sees of the screen as it is drawn at a size; the pressing is done at the usual size.
        local function sized(width, height, unit, touch, look)
            local had_unit, had_touch = ui.unit, ui.touch
            ui.unit, ui.touch = unit, touch
            texts, fills = {}, {}
            local ok, why = pcall(function() draw(width, height) look() end)
            ui.unit, ui.touch = had_unit, had_touch
            show()
            if not ok then error(why, 0) end
        end
        local function phone(look) sized(1600, 720, 2, 90, look) end
        -- A phone, a window and a small screen.
        local SIZES = {{width = 1600, height = 720, unit = 2, touch = 90, name = "1600x720"},
                       {width = 1280, height = 720, unit = 1, touch = 0, name = "1280x720"},
                       {width = 640, height = 480, unit = 1, touch = 0, name = "640x480"}}
        local function each_size(look)
            for _, size in ipairs(SIZES) do
                sized(size.width, size.height, size.unit, size.touch, function() look(size) end)
            end
        end
        local function fits(where, width, height)
            width, height = width or 1600, height or 720
            -- The row of tabs is wider than a small window on purpose (it scrolls): left out.
            local tabs = has("Cards")
            tabs = tabs and tabs.middle
            for _, t in ipairs(texts) do
                if t.middle ~= tabs then
                assert(t.x >= 0 and t.x < width and t.middle >= 0 and t.middle <= height,
                       where .. ": a text past the screen: " .. t.text .. " at " .. t.x .. ", " .. t.middle)
                end
            end
            for _, f in ipairs(fills) do
                if not (tabs and f.y <= tabs and tabs < f.y + f.h) then
                assert(f.x >= 0 and f.x + f.w <= width and f.y >= 0 and f.y + f.h <= height,
                       where .. ": a box past the screen: " .. f.x .. ", " .. f.y .. ", " .. f.w .. ", " .. f.h)
                end
            end
        end
        -- The buttons and fields (not the lists): their boxes must not overlap each other.
        local function apart(where)
            local boxes = {}
            for _, t in ipairs(texts) do
                local found
                for _, f in ipairs(fills) do
                    if f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then found = f end
                end
                -- The title bar is no button: it starts at the corner.
                if found and found.h <= 90 and not (found.x == 0 and found.y == 0) then boxes[#boxes + 1] = {text = t.text, x = found.x, y = found.y,
                                                                      w = found.w, h = found.h} end
            end
            for i = 1, #boxes do
                for j = i + 1, #boxes do
                    local a, b = boxes[i], boxes[j]
                    local one = a.x == b.x and a.y == b.y and a.w == b.w and a.h == b.h -- a row and its count
                    assert(one or a.x >= b.x + b.w or b.x >= a.x + a.w or a.y >= b.y + b.h or b.y >= a.y + a.h,
                           where .. ": two over each other: " .. a.text .. ", " .. b.text)
                end
            end
        end
        -- A list's height: the panel filled under its first row, down to its last.
        local function list_height(id_text, where, chosen)
            local first = has(id_text)
            assert(first, where .. ": no row " .. id_text)
            local panel
            for _, f in ipairs(fills) do
                if f.y <= first.middle and first.middle < f.y + f.h and f.x <= first.x and first.x < f.x + f.w
                   and f.w < 1600 and not (f.h == 90 and id_text == chosen) then
                    panel = f
                end
            end
            assert(panel, where .. ": no list under " .. id_text)
            return panel.h
        end
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 4, id = "wand", name = "Wand"}},
                                   duelists = {{id = "a", copy = "Simon Muran"}}}}})
        press("Old")
        press("Equips")
        press("+  Wand")
        local row = 90
        for _, each in ipairs({{"Equips, with a hint", "+  Wand", 2.3}, {"Equips", "004  Card 4", 2.8}}) do
            press(each[2])
            phone(function()
                fits(each[1])
                apart(each[1])
                local high = list_height("001  Card 1", each[1])
                assert(high >= each[3] * row, each[1] .. ": the monsters list is " .. high .. " high, under " .. each[3] .. " rows")
            end)
        end
        -- A button or field text drawn twice in one draw: the ids are each one widget.
        local ONCE = {"Add a duelist...", "Remove", "Add", "Cancel", "Add a monster", "Take it out", "As on the disc"}
        local function once(where)
            local seen = {}
            for _, t in ipairs(texts) do seen[t.text] = (seen[t.text] or 0) + 1 end
            for _, text in ipairs(ONCE) do
                assert((seen[text] or 0) <= 1, where .. ": drawn " .. (seen[text] or 0) .. " times: " .. text)
            end
        end
        -- Every text once, and all of it inside the screen.
        local function whole(where, size)
            fits(where, size.width, size.height)
            once(where)
        end
        press("Duelists")
        press("a  Simon Muran")
        each_size(function(size)
            whole("Duelists, chosen, " .. size.name, size)
            apart("Duelists, chosen, " .. size.name)
            local field = starts("Its name") or has("")
            assert(field, "Duelists, " .. size.name .. ": no name field of the chosen entry")
        end)
        -- None chosen: the prompt, the buttons and the list.
        press("a  Simon Muran") -- the name field: Enter finishes it, and the press on it selects nothing
        each_size(function(size) whole("Duelists, none chosen, " .. size.name, size) end)
        -- The Add panel: Id and Name side by side on a phone, and an empty id's reason on the screen.
        press("Add a duelist...")
        each_size(function(size)
            whole("The Add panel, " .. size.name, size)
        end)
        press("Add")
        each_size(function(size)
            whole("The Add panel refused, " .. size.name, size)
            local why = has("Give it an id")
            assert(why, "The Add panel, " .. size.name .. ": no reason for an empty id")
            assert(why.middle <= size.height, "The Add panel, " .. size.name .. ": the reason past the screen: " .. why.middle)
        end)
        press("Cancel")
        -- A refused entry chosen: its reason is on the screen.
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", duelists = {{id = "a", copy = "Simon Muran"}, {id = "a", copy = "Teana"}}}}})
        press("Old")
        press("Duelists")
        press("a  Teana")
        phone(function()
            local why = starts("duelists[1]: a is already taken")
            assert(why, "the refused entry's reason is drawn")
            assert(why.middle <= 720, "the refused entry's reason is on the screen: " .. why.middle)
            assert(starts("Name: Teana") or starts("Name: "), "and its name under it")
            fits("Duelists, refused")
            apart("Duelists, refused")
        end)
    end)
    check("54h. one search at a time", function()
        -- The searches drawn now, by their "Search" label.
        local function searches()
            local count = 0
            for _, t in ipairs(texts) do
                if t.text == "Search" then count = count + 1 end
            end
            return count
        end
        -- Opens a picker, types in it, and cancels: the screen's search keeps what was typed before.
        local function once(tab, search, opener, typed, cancel)
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old", cards = {{copy = 4, id = "wand", name = "Wand"}}}}})
            press("Old")
            press(tab)
            press(search)
            type("card")
            if tab == "Equips" then press("+  Wand") end
            if tab == "Rituals" then press("024  Card 24") end
            press(opener)
            assert(searches() == 1, tab .. ": one search with the picker open, not " .. searches())
            press("A name or number")
            type(typed)
            press(cancel)
            -- The search drawn again: its text was "card", and the picker's typing did not go into it.
            local field = has("card")
            assert(field, tab .. ": the screen's search has its text after Cancel, not " ..
                   tostring(searches() > 0 and after("Search") or "none"))
            assert(searches() == 1, tab .. ": one search after Cancel, not " .. searches())
        end
        once("Equips", "Monster name or number", "Add a monster", "1", "Cancel")
        once("Fusions", "Card name or number", "First card", "1", "Cancel")
        once("Rituals", "Card name or number", "Card 2", "1", "Cancel")
        show()
    end)

    -- What sdl.c calls on the editor when the on-screen keyboard hides (main.lua's keyboard_hidden), then the redraw
    -- the panel makes after an event.
    local function app_keyboard_hidden() local redraw = event({type = "keyboard", shown = false}) show() return redraw end

    -- A picker opened: Fusions' First card, Equips' Add a monster (an equip chosen first), Rituals' first tribute.
    local function picker_of(tab, before, opener)
        open_own()
        press(tab)
        if before then before() end
        press(opener)
        assert(has("Cancel") and has("A name or number"), tab .. ": the picker is open")
    end

    check("54i. opening a picker puts the focus in its search at once: Fusions, Equips and Rituals", function()
        -- The ritual's result button too, not only a tribute: it opens the picker its own way.
        for _, each in ipairs({{"Fusions", nil, "First card"},
                               {"Equips", function() press("004  Card 4") end, "Add a monster"},
                               {"Rituals", function() press("024  Card 24") end, "Card 2"},
                               {"Rituals", function() press("024  Card 24") end, "Card 5"}}) do
            picker_of(each[1], each[2], each[3])
            assert(focused_field() == "A name or number",
                   each[1] .. " (" .. each[3] .. "): the search has the focus at once, not " .. tostring(focused_field()))
            type("card 6")
            assert(has("006  Card 6"), each[1] .. " (" .. each[3] .. "): typed at once")
        end
    end)

    check("54j. Enter in a picker's search takes the first row found, as a tap would, and closes the picker", function()
        picker_of("Fusions", nil, "First card")
        press("A name or number")
        type("card 20")
        assert(has("020  Card 20"), "Fusions: the row found")
        key("enter")
        assert(not has("Cancel"), "Fusions: the picker is closed")
        assert(starts("Card 20 +"), "Fusions: the first card found is the one taken: " .. tostring((starts("Card"))))
        picker_of("Equips", function() press("004  Card 4") end, "Add a monster")
        press("A name or number")
        type("card 6")
        key("enter")
        assert(not has("Cancel"), "Equips: the picker is closed")
        assert(has("006  Card 6"), "Equips: the first card found is in the equip's list")
        picker_of("Rituals", function() press("024  Card 24") end, "Card 2")
        press("A name or number")
        type("card 22")
        key("enter")
        assert(not has("Cancel"), "Rituals: the picker is closed")
        assert(starts("Card 22 + Card 3 + Card 4 = Card 5"),
               "Rituals: the first card found is the tribute: " .. tostring((starts("Card"))))
        -- Enter with nothing found: the picker stays open, and the search keeps the focus (the keyboard stays up).
        for _, each in ipairs({{"Fusions", nil, "First card"},
                               {"Equips", function() press("004  Card 4") end, "Add a monster"},
                               {"Rituals", function() press("024  Card 24") end, "Card 2"}}) do
            picker_of(each[1], each[2], each[3])
            press("A name or number")
            type("zzzz")
            key("enter")
            assert(has("Cancel"), each[1] .. ": nothing found, the picker stays open")
            -- focused_field is the focused field's drawn text, here what was typed, not the placeholder.
            assert(focused_field() == "zzzz",
                   each[1] .. ": nothing found, the search keeps the focus: " .. tostring(focused_field()))
        end
    end)

    check("54k. Escape in a picker leaves the field, then closes it, and the card picked before stays", function()
        -- Equips: a monster picked, the picker opened again and escaped twice; then a search finding nothing.
        open_own()
        press("Equips")
        press("004  Card 4")
        press("Add a monster")
        press("A name or number")
        type("card 6")
        press("006  Card 6")
        assert(has("006  Card 6"), "the monster is in the equip's list")
        press("Add a monster")
        press("A name or number")
        key("escape")
        assert(has("Cancel"), "the first Escape leaves the field: the picker stays")
        assert(focused_field() == nil, "and no field has the focus")
        key("escape")
        assert(not has("Cancel"), "the second Escape closes it")
        assert(has("006  Card 6"), "and the pair picked before is still in the list")
        press("Save")
        local entries = saved[#saved].equips
        local in_file = false
        for _, value in ipairs(entries and entries[1].add or {}) do in_file = in_file or value == 6 end
        assert(in_file, "the file has it: " .. tostring(entries and entries[1].add and table.concat(entries[1].add, " ")))
        press("Add a monster")
        press("A name or number")
        type("zzzz")
        assert(not has("006  Card 6"), "a search that finds nothing")
        key("escape")
        key("escape")
        assert(not has("Cancel") and has("006  Card 6"), "the pair stays after a search that found nothing")
        -- Rituals: a tribute set, the picker opened again and escaped twice.
        open_own()
        press("Rituals")
        press("024  Card 24")
        press("Card 2")
        press("A name or number")
        type("card 22")
        press("022  Card 22")
        assert(starts("Card 22 + Card 3 + Card 4 = Card 5"), "the tribute is set")
        press("Card 22")
        press("A name or number")
        key("escape")
        key("escape")
        assert(not has("Cancel") and starts("Card 22 + Card 3 + Card 4 = Card 5"), "the tribute stays after two Escapes")
        press("Save")
        local rule = saved[#saved].rituals[1]
        assert(rule and rule.tributes[1] == 22, "the file has it: " .. tostring(rule and rule.tributes and rule.tributes[1]))
        -- Fusions: the First card set, the picker opened again and escaped twice.
        open_own()
        press("Fusions")
        press("First card")
        press("A name or number")
        type("card 20")
        press("020  Card 20")
        assert(starts("Card 20 +"), "the first card is set")
        press("First card")
        press("A name or number")
        key("escape")
        key("escape")
        assert(not has("Cancel") and starts("Card 20 +"), "the first card stays after two Escapes")
    end)

    check("54l. with a picker open and its search focused, its rows are drawn above a finger's keyboard", function()
        -- Pressed at the usual size (960x720, no finger), then drawn at the phone's to look at it, as 54g does.
        local function at_phone(width, height, unit, touch, look)
            local had_unit, had_touch = ui.unit, ui.touch
            ui.unit, ui.touch = unit, touch
            texts, fills = {}, {}
            local ok, why = pcall(function() draw(width, height) look() end)
            ui.unit, ui.touch = had_unit, had_touch
            show()
            if not ok then error(why, 0) end
        end
        -- The line a finger's keyboard starts at: main.lua's app.above_keyboard.
        local function keyboard_line(height) return height * 9 // 20 end
        for _, size in ipairs({{1600, 720, 2, 90}, {640, 480, 1, 90}}) do
            local width, height, unit, touch = size[1], size[2], size[3], size[4]
            local top_of_keyboard = keyboard_line(height)
            local where = width .. "x" .. height .. ", touch " .. touch .. ": "
            -- The picker's found rows: the ones drawn after its search field, as "nnn  Name" or "+  Name".
            local function rows_above(what)
                assert(focused_field() == "A name or number", where .. what .. ": the search is focused")
                local search = has("A name or number")
                assert(search, where .. what .. ": the search is drawn")
                local count = 0
                for _, t in ipairs(texts) do
                    if t.middle > search.middle and (t.text:match("^%d%d%d  ") or t.text:sub(1, 3) == "+  ") then
                        count = count + 1
                        assert(t.middle < top_of_keyboard,
                               where .. what .. ': "' .. t.text .. '" is under the keyboard: ' .. t.middle ..
                               " past " .. top_of_keyboard)
                    end
                end
                assert(count > 0, where .. what .. ": no found row is drawn")
            end
            open_own()
            press("Fusions")
            press("First card")
            at_phone(width, height, unit, touch, function() rows_above("Fusions") end)
            open_own()
            press("Equips")
            press("004  Card 4")
            press("Add a monster")
            at_phone(width, height, unit, touch, function() rows_above("Equips") end)
            open_own()
            press("Rituals")
            press("024  Card 24")
            press("Card 2")
            at_phone(width, height, unit, touch, function() rows_above("Rituals") end)
        end
    end)

    check("54m. the system hiding the keyboard leaves the field as one Escape does: the picker stays, and the next Escape closes it", function()
        -- A phone's first Back is taken by Android to hide the keyboard: the editor gets no key, only
        -- keyboard_hidden (from sdl.c, for the field it started the keyboard for).
        ui.touch = 44
        open_own()
        press("Fusions")
        press("First card")
        press("A name or number")
        type("card 20")
        -- focused_field is the focused field's drawn text: what was typed, not the placeholder.
        assert(focused_field() == "card 20", "the search is focused, the keyboard up")
        assert(app_keyboard_hidden(), "the system hides it")
        assert(focused_field() == nil, "the field is left, as an Escape leaves it")
        assert(has("Cancel"), "and the picker stays open")
        -- The search is still drawn, unfocused: its text is kept, not lost (an unfocused field draws it as it is).
        assert(has("card 20"), "the search's text is kept, not lost")
        key("escape")
        assert(not has("Cancel"), "the next Escape closes the picker")
        -- The keyboard hiding while no field is focused does nothing.
        assert(app_keyboard_hidden() == false, "no field focused: nothing hidden")
        -- Another picker's search: it is left too, and that picker stays open.
        press("First card")
        press("A name or number")
        press("Cancel")
        press("Second card")
        press("A name or number")
        assert(app_keyboard_hidden(), "hidden")
        assert(focused_field() == nil and has("Cancel"), "the second search is left, the picker still open")
        -- With a question up the field keeps its focus (the question answers the next key first, as Escape does):
        -- a change not saved makes it ask, and the picker's search has the focus. The change is made as
        -- changed_mod does it (check 5): a new mod, card 1, its ATK typed.
        start()
        create_mod("My Mod 2!")
        press("001  Card 1")
        press("1000")
        type("1500")
        press("Fusions")
        press("First card")
        -- The bar is not drawn with the keyboard up (the picker takes the window): the question comes from the
        -- window's Close, which the C side calls (request_close), as 40y does.
        assert(not has("Back"), "no bar while the picker takes the window")
        assert(request_close() == false, "the window's Close asks first")
        show()
        assert(has("Keep editing"), "the question is up")
        assert(app_keyboard_hidden() == false, "the question keeps the field")
        assert(focused_field(), "the field keeps its focus: " .. tostring(focused_field()))
        press("Keep editing")
        assert(not has("Keep editing"), "the question is answered")
        -- And while events wait for the next draw, the field keeps its focus too: a picker opened leaves what is
        -- typed waiting until the draw that puts the search on the screen.
        open_own()
        press("Equips")
        press("004  Card 4")
        local add = has("Add a monster")
        assert(add, "the picker's button is drawn")
        event({type = "down", x = add.x, y = add.middle, button = 1})
        event({type = "up", x = add.x, y = add.middle, button = 1})
        event({type = "text", text = "c"}) -- waits: the search is drawn after the focus it was given
        assert(app_keyboard_hidden() == false, "a waiting event keeps the field")
        show()
        ui.touch = 0
    end)

    check("54c. a file's equip with the own monster: a fit, taken out and saved, and the card free after", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   equips = {{card = 4, add = {"mod:ding:1"}, remove = {}}}}}})
        press("Old")
        press("Equips")
        press("004  Card 4")
        assert(has("+  Ding"), "the file's pair is a fit")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in the equip"), "refused first: " .. tostring((starts("Still"))))
        press("Equips")
        press("004  Card 4")
        press("+  Ding")
        press("Take it out")
        assert(not has("+  Ding"), "taken out")
        press("Save")
        local entries = saved[#saved].equips or {}
        assert(#entries == 1 and entries[1].card == 4, "one edit for card 4: " .. #entries)
        assert(entries[1].own_at == 1, "the file's own entry: " .. tostring(entries[1].own_at))
        for _, value in ipairs(entries[1].add or {}) do assert(value ~= 723, "not in add") end
        for _, value in ipairs(entries[1].remove or {}) do assert(value ~= 723, "nor in remove") end
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not starts("Still in the equip"), "allowed after: " .. tostring((starts("Still"))))
    end)

    check("54e. a hand-written equip still names the card: the edit takes it out, and the card stays held", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   equips = {{card = 4, add = {"mod:ding:1"}}}}}})
        press("Old")
        press("Equips")
        press("004  Card 4")
        assert(has("+  Ding"), "the file's pair is a fit")
        press("+  Ding")
        press("Take it out")
        assert(not has("+  Ding"), "taken out")
        press("Save")
        local entries = saved[#saved].equips or {}
        assert(#entries == 1 and entries[1].card == 4, "one edit for card 4: " .. #entries)
        assert(entries[1].own_at == 0, "no own entry: " .. tostring(entries[1].own_at))
        assert(#(entries[1].remove or {}) == 1 and entries[1].remove[1] == 723, "723 removed")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in the equip"), "still refused: " .. tostring((starts("Still"))))
    end)

    check("54f. an own Equip's pair and the card taken out in one Save: the card is in the last argument, nothing left unsaved", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 7, id = "ding", name = "Ding"}, {copy = 4, id = "wand", name = "Wand"}},
                                   equips = {{card = "mod:wand:1", add = {1}, remove = {}}}}}})
        press("Old")
        press("Equips")
        press("+  Wand")
        assert(has("001  Card 1"), "the own entry's pair is a fit")
        press("001  Card 1")
        press("Take it out")
        assert(not has("001  Card 1"), "the pair is taken out")
        press("Cards")
        press("+  Wand")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in an equip of"), "still named by the pair's rule: " .. tostring((starts("Still"))))
        -- The pair put back as on the disc: the rule is deleted, and the card goes.
        press("Equips")
        press("+  Wand")
        press("Add a monster")
        press("001  Card 1")
        press("Cards")
        press("+  Wand")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Wand"), "nothing names it any more: it goes")
        press("Save")
        assert(#saved == 1, "Save happens")
        local id = 724
        local s = saved[1]
        for _, entry in ipairs(s.equips or {}) do
            local names = entry.card == id
            for _, value in ipairs(entry.add or {}) do names = names or value == id end
            for _, value in ipairs(entry.remove or {}) do names = names or value == id end
            if names then
                assert(s.own and s.own[id] == "mod:wand:1",
                       "an edit naming it has it in the last argument: " .. tostring((s.own and s.own[id])))
            end
        end
        assert(not project_unsaved(), "nothing is left unsaved")
        press("Save")
        assert(#saved == 1, "a second Save writes nothing")
    end)

    check("54d. a file's equip naming another mod's card is left alone: Save has no equips", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   equips = {{card = 4, add = {"other:card:1"}}}}}})
        press("Old")
        press("Equips")
        press("Save")
        assert(#saved == 0, "nothing changed: the equips are left as they are")
    end)

    check("55a. Rituals: an own copy of a Ritual card is listed first, its page its base's with the hint", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 24, id = "rit", name = "Rit"}}}}})
        press("Old")
        press("Rituals")
        local own, disc = has("+  Rit"), has("024  Card 24")
        assert(own, "the own ritual is listed")
        assert(disc and own.middle < disc.middle,
               "and first: " .. tostring(own.middle) .. " is not above " .. tostring(disc and disc.middle))
        press("+  Rit")
        local line = starts("Card 2 + Card 3 + Card 4 = Card 5")
        assert(line, "its base's recipe: " .. tostring(line and line.text))
        assert(has("It makes what Card 24 makes, as its copy"),
               "with the hint: " .. tostring((has_part("It makes") and has_part("It makes").text)))
        press("Save")
        assert(#saved == 0, "nothing is unsaved by looking: " .. #saved)
    end)

    check("55b. Rituals: a tribute changed to an own monster: both own cards by number, their texts in `own`", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 24, id = "rit", name = "Rit"}, {copy = 7, id = "mon", name = "Mon"}}}}})
        press("Old")
        press("Rituals")
        press("+  Rit")
        press("Card 2")
        press("A name or number")
        type("mon")
        press("+  Mon")
        local line = starts("Mon + Card 3 + Card 4 = Card 5")
        assert(line, "the tribute shown: " .. tostring(line and line.text))
        press("Save")
        local s = saved[#saved]
        local rules = s and s.rituals or {}
        local rule
        for _, each in ipairs(rules) do if each.card == 723 then rule = each end end
        assert(rule, "a rule for the own ritual")
        assert(rule.tributes and rule.tributes[1] == 724,
               "its tribute is the own monster: " .. tostring(rule.tributes and rule.tributes[1]))
        local own = (s and s.own) or {}
        assert(own[723] == "mod:rit:1", "the ritual's text: " .. tostring(own[723]))
        assert(own[724] == "mod:mon:1", "the monster's text: " .. tostring(own[724]))
        for _, each in ipairs(rules) do assert(each.card ~= 24, "no rule for the base: " .. tostring(each.card)) end
        press("024  Card 24")
        local base = starts("Card 2 + Card 3 + Card 4 = Card 5")
        assert(base, "the base's ritual is unchanged: " .. tostring(base and base.text))
    end)

    check("55c. Rituals: the result an own card, then As its base: the base's recipe, and no body saved", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 24, id = "rit", name = "Rit"}, {copy = 25, id = "alt", name = "Alt"}},
                                   rituals = {{card = "mod:rit:1", tributes = {2}, result = 5}}}}})
        press("Old")
        press("Rituals")
        press("+  Rit")
        press("Card 5")
        press("A name or number")
        type("alt")
        press("+  Alt")
        local line = starts("Card 2 = Alt")
        assert(line, "the result shown: " .. tostring(line and line.text))
        press("As its base")
        line = starts("Card 2 + Card 3 + Card 4 = Card 5")
        assert(line, "the base's recipe again: " .. tostring(line and line.text))
        assert(has("It makes what Card 24 makes, as its copy"),
               "with the hint: " .. tostring((has_part("It makes") and has_part("It makes").text)))
        press("Save")
        local rules = saved[#saved] and saved[#saved].rituals or {}
        local rule
        for _, each in ipairs(rules) do if each.card == 723 then rule = each end end
        assert(rule, "a rule for it")
        assert(rule.own_at == 1, "the file's entry: " .. tostring(rule.own_at))
        assert(rule.tributes == nil and rule.result == nil,
               "no body: " .. tostring(rule.tributes) .. " " .. tostring(rule.result))
    end)

    check("55d. Rituals: a file's rule by texts is shown with the names, and is not unsaved", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 24, id = "rit", name = "Rit"}, {copy = 7, id = "mon", name = "Mon"}},
                                   rituals = {{card = "mod:rit:1", tributes = {2, {card = "mod:mon:1"}}, result = 5}}}}})
        press("Old")
        press("Rituals")
        press("+  Rit")
        local line = starts("Card 2 + Mon = Card 5")
        assert(line, "the names of the file's texts: " .. tostring(line and line.text))
        assert(not project_unsaved(), "not unsaved: " .. #saved)
        local count = #saved
        press("Save")
        assert(#saved == count, "a second Save writes nothing: " .. #saved)
    end)

    check("55e. Rituals: Take it out is refused while a ritual names the card, each way, and goes after", function()
        local function take_out()
            press("Cards")
            press("+  Mon")
            press("Frame, text, drops")
            press("Take it out")
        end
        local function refused()
            local said = starts("Still in a ritual of")
            assert(said, "refused: " .. tostring(texts[#texts] and texts[#texts].text))
        end
        local function open(rituals)
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old",
                                       cards = {{copy = 24, id = "rit", name = "Rit"},
                                                {copy = 24, id = "mon", name = "Mon"}},
                                       rituals = rituals}}})
            press("Old")
        end
        -- As the ritual of a rule: its own rule, set on the screen.
        open()
        press("Rituals")
        press("+  Mon")
        press("Card 2")
        press("A name or number")
        type("card 1")
        press("001  Card 1")
        take_out()
        refused()
        press("Rituals")
        press("+  Mon")
        press("As its base")
        press("Cards")
        press("+  Mon")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Mon"), "taken out after As its base")
        -- As a tribute of another ritual.
        open()
        press("Rituals")
        press("024  Card 24")
        press("Card 2")
        press("A name or number")
        type("mon")
        press("+  Mon")
        take_out()
        refused()
        press("Rituals")
        press("024  Card 24")
        press("Mon")
        press("A name or number")
        type("card 1")
        press("001  Card 1")
        press("Cards")
        press("+  Mon")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Mon"), "taken out after another tribute")
        -- As the result.
        open()
        press("Rituals")
        press("024  Card 24")
        press("Card 5")
        press("A name or number")
        type("mon")
        press("+  Mon")
        take_out()
        refused()
        press("Rituals")
        press("024  Card 24")
        press("Mon")
        press("A name or number")
        type("card 9")
        press("009  Card 9")
        press("Cards")
        press("+  Mon")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Mon"), "taken out after another result")
    end)

    check("55f. Rituals: the own rule deleted and the card taken out in one Save: the entry is left out", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 24, id = "rit", name = "Rit"}, {copy = 7, id = "mon", name = "Mon"}},
                                   rituals = {{card = "mod:rit:1", tributes = {"mod:mon:1"}, result = 5}}}}})
        press("Old")
        press("Rituals")
        press("+  Rit")
        press("As its base")
        press("Cards")
        press("+  Mon")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Mon"), "the card goes: the rule no longer names it")
        press("Save")
        assert(#saved == 1, "Save happens: " .. #saved)
        local rules = saved[1].rituals or {}
        local rule
        for _, each in ipairs(rules) do if each.card == 723 then rule = each end end
        assert(rule and rule.own_at == 1, "the file's own entry: " .. tostring(rule and rule.own_at))
        assert(rule.tributes == nil and rule.result == nil,
               "left out, no body: " .. tostring(rule.tributes) .. " " .. tostring(rule.result))
        assert(not project_unsaved(), "nothing is unsaved after")
    end)

    check("55g. Rituals: a copy shows its base's gate, and still gets a rule of its own", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   settings = {{key = "gate", type = "toggle"}},
                                   cards = {{copy = 24, id = "rit", name = "Rit"},
                                            {copy = 24, id = "mon", name = "Mon"}},
                                   rituals = {{card = 24, tributes = {2, 3, 4}, result = 9,
                                               setting = "gate", value = 1}}}}})
        press("Old")
        press("Rituals")
        -- The copy has no rule of its own: it makes what its base makes, its gate too.
        press("+  Rit")
        assert(starts("Another rule takes over while"), "the copy's page notes the base's gate: " ..
               tostring(texts[#texts] and texts[#texts].text))
        -- Its result changed: it gets a rule of its own, whatever the base's.
        press("Card 5")
        press("A name or number")
        type("mon")
        press("+  Mon")
        press("Save")
        assert(#saved == 1, "Save happens: " .. #saved)
        local rules = saved[1].rituals or {}
        local own
        for _, each in ipairs(rules) do
            assert(each.card ~= 24, "nothing is written for the gated base")
            if each.card == 723 then own = each end
        end
        assert(own, "the copy's rule is written, card 723")
        assert(own.result == 724, "with the own monster picked as its result: " .. tostring(own.result))
    end)

    check("56a. Packs: an own card by its name in the picker, first and as \"+  Name\", put in a rarity: saved by its text, its weight changed and 0", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}}}}})
        press("Old")
        local function tab(name) while not has(name) do press("More") end press(name) end
        tab("Packs")
        press("New")
        press("Its cards")
        press("Add a card")
        type("Ding")
        local first
        for _, t in ipairs(texts) do
            if t.text:find("^%d%d%d  ") or t.text:find("^%+  ") then
                if not first or t.middle < first.middle then first = t end
            end
        end
        assert(has("+  Ding"), "the own card is in the picker: " .. tostring(first and first.text))
        assert(first and first.text == "+  Ding", "and first: " .. tostring(first and first.text))
        press("+  Ding")
        type("5")
        key("enter")
        press("Done")
        press("Its cards")
        assert(has("+  Ding"), "the rarity's list shows it: " .. tostring(has("+  Ding") and has("+  Ding").text))
        press("Save")
        local pack = saved[1].members.packs[1]
        local own = "mod:ding:1"
        assert(pack.cards[own] == 5, "its weight: " .. tostring(pack.cards[own]))
        for k in pairs(pack.cards) do
            assert(math.type(k) ~= "number" or k <= 722, "no number above 722: " .. tostring(k))
        end
        press("+  Ding")
        press("5")
        type("7")
        key("enter")
        press("+  Ding")
        press("7")
        type("0")
        key("enter")
        press("Save")
        local again = saved[2].members.packs[1]
        assert(again.cards[own] == nil, "0 takes it out of the same key: " .. tostring(again.cards[own]))
    end)

    check("56b. Starter: an own card in a deck of 40 and in a pool, saved by its text", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}}}}})
        press("Old")
        press("Starter")
        press("New deck")
        press("Add a card")
        type("Kuriboh")
        key("enter")
        type("37")
        key("enter")
        press("Add a card")
        type("Card 2")
        press("002  Card 2")
        type("3")
        key("enter")
        assert(not has_part("of 40 cards"), "forty at first: " .. tostring(has_part("of 40 cards") and has_part("of 40 cards").text))
        press("002  Card 2")
        press("Take out")
        press("Add a card")
        type("Ding")
        press("+  Ding")
        type("3")
        key("enter")
        assert(not has_part("leaves it out"),
               "forty with the own card, no problem: " .. tostring(has_part("leaves it out") and has_part("leaves it out").text))
        press("New pool")
        press_beside("Draws")
        type("12")
        key("enter")
        press("Add a card")
        type("Ding")
        press("+  Ding")
        type("5")
        key("enter")
        press("Save")
        local deck = saved[1].members.starter[1]
        assert(deck["mod:ding:1"] == 3, "the deck's own card: " .. tostring(deck["mod:ding:1"]))
        local pool = saved[1].members.starter_pools[1]
        assert(pool.cards["mod:ding:1"] == 5, "the pool's own card: " .. tostring(pool.cards["mod:ding:1"]))
    end)

    check("56c. Tower: an own card in a floor's deck and in its reward, saved by its text", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}}}}})
        press("Old")
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function reach(name)
            for _ = 1, 20 do
                if has(name) then return press(name) end
                event({type = "wheel", x = 700, y = 500, wheel = -1})
                show()
            end
            error("not to be reached: " .. name)
        end
        tab("Tower")
        press("New")
        press("001  Simon Muran")
        reach("Its deck")
        press("Add a card")
        type("Ding")
        press("+  Ding")
        type("3")
        key("enter")
        press("Done")
        reach("Cards, first win")
        press("Add a card")
        type("Ding")
        press("+  Ding")
        press("Done")
        press("Save")
        local floor = saved[1].members.tower.floors[1]
        assert(floor.deck["mod:ding:1"] == 3, "the floor's deck: " .. tostring(floor.deck["mod:ding:1"]))
        assert(floor.reward.cards[1] == "mod:ding:1", "its reward: " .. tostring(floor.reward.cards[1]))
    end)

    check("56d. the three members by text are shown by name and are not unsaved; a bare 723 is no own card", function()
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function reach(name)
            for _ = 1, 20 do
                if has(name) then return press(name) end
                event({type = "wheel", x = 700, y = 500, wheel = -1})
                show()
            end
            error("not to be reached: " .. name)
        end
        local function open(manifest)
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old",
                                       cards = {{copy = 7, id = "ding", name = "Ding"}},
                                       packs = setmetatable({{name = "P", cards = manifest.pack}}, {__list = true}),
                                       starter = manifest.deck,
                                       tower = {floors = setmetatable({{duelist = "1", deck = manifest.tower_deck}}, {__list = true})}}}})
            press("Old")
        end
        open({pack = {["mod:ding:1"] = 5}, deck = {["mod:ding:1"] = 1}, tower_deck = {["mod:ding:1"] = 1}})
        tab("Packs")
        press("P")
        press("Its cards")
        assert(has("+  Ding"), "the pack's own card by its name: " .. tostring(has("+  Ding") and has("+  Ding").text))
        tab("Starter")
        press("Deck 1")
        assert(has("+  Ding"), "the starter deck's: " .. tostring(has("+  Ding") and has("+  Ding").text))
        tab("Tower")
        press("1  Simon Muran")
        reach("Its deck")
        assert(has("+  Ding"), "the floor's deck: " .. tostring(has("+  Ding") and has("+  Ding").text))
        assert(not project_unsaved(), "nothing is unsaved: " .. #saved)
        press("Save")
        assert(#saved == 0, "a second Save writes nothing: " .. #saved)
        open({pack = {["723"] = 5}, deck = {["723"] = 1}, tower_deck = {["723"] = 1}})
        tab("Packs")
        press("P")
        press("Its cards")
        assert(not has("+  Ding"), "a bare 723 is no own card in a pack: " ..
               tostring(has("+  Ding") and has("+  Ding").text))
        tab("Starter")
        press("Deck 1")
        assert(not has("+  Ding"), "nor in a starter deck: " .. tostring(has("+  Ding") and has("+  Ding").text))
        tab("Tower")
        press("1  Simon Muran")
        reach("Its deck")
        assert(not has("+  Ding"), "nor in a floor's deck: " .. tostring(has("+  Ding") and has("+  Ding").text))
    end)

    check("56e. Take it out is refused while a pack, a starter or the tower names the card, and goes after", function()
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function reach(name)
            for _ = 1, 20 do
                if has(name) then return press(name) end
                event({type = "wheel", x = 700, y = 500, wheel = -1})
                show()
            end
            error("not to be reached: " .. name)
        end
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old",
                                   cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   packs = setmetatable({{name = "P", cards = {["mod:ding:1"] = 5}}}, {__list = true}),
                                   starter = {["mod:ding:1"] = 1},
                                   tower = {floors = setmetatable({{duelist = "1", deck = {["mod:ding:1"] = 1}}}, {__list = true})}}}})
        press("Old")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(starts("Still in"), "refused: " .. tostring(texts[#texts] and texts[#texts].text))
        tab("Packs")
        press("P")
        press("Its cards")
        press("+  Ding")
        press("Take out")
        tab("Starter")
        press("Deck 1")
        press("+  Ding")
        press("Take out")
        tab("Tower")
        press("1  Simon Muran")
        reach("Its deck")
        press("+  Ding")
        press("Take out")
        press("Cards")
        press("+  Ding")
        press("Frame, text, drops")
        press("Take it out")
        assert(not has("+  Ding"), "nothing names it any more: it goes")
    end)

    check("56f. Starter: the warning of too many copies names an own card", function()
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = "Ding"}},
                                   starter = {["mod:ding:1"] = 40}}}})
        press("Old")
        press("Starter")
        local said = has_part("Build Deck takes no more than 3 back")
        assert(said and said.text:sub(1, 6) == "Ding: ", "the warning: " .. tostring(said and said.text))
    end)

    -- The Values tab's "Duel screen" group, for "ui": {"duel": {...}} of mod.json.
    ;(function()
        local function tab(name) while not has(name) do press("More") end press(name) end
        -- A row below the window: the wheel brings it in sight, then it is pressed. The wheel goes on the numbers
        -- list itself (the right part of the window; the bar's texts are drawn after it, so texts[#texts] may be
        -- outside the list), three rows a turn, forty turns for the whole list.
        local function reach(name)
            for _ = 1, 40 do
                if has(name) then return press(name) end
                event({type = "wheel", x = 700, y = 400, wheel = -1})
                show()
            end
            error("not to be reached: " .. name)
        end
        -- `type` is the test's own (it types into a field), so a table is told by next.
        local function table_like(value) return pcall(next, value) end
        local function same(want, got, where)
            where = where or "ui"
            if want == got then return end
            if not table_like(want) then
                assert(false, where .. ": want " .. tostring(want) .. ", got " .. tostring(got))
            end
            assert(table_like(got), where .. ": want a table, got " .. tostring(got))
            for k, v in pairs(want) do same(v, got[k], where .. "." .. tostring(k)) end
            for k, v in pairs(got) do assert(want[k] ~= nil, where .. ": not wanted " .. tostring(k) .. " = " .. tostring(v)) end
        end
        local function open_group()
            tab("Values")
            reach("Duel screen")
        end

        check("58a. Values: a number, a yes or no, a colour and a word of the duel's screen, saved under ui", function()
            start()
            create_mod("My Mod 2!")
            open_group()
            reach("Your LP: up or down")
            type("12")
            key("enter")
            press("Done")
            reach("Your LP: hidden")
            press("No")
            assert(has("Yes"), "the yes turned on: " .. tostring(has("Yes") and has("Yes").text))
            key("escape")
            reach("Your LP: tint")
            type("FF8000")
            press("Done")
            reach("Your LP: its word")
            type("ME")
            press("Done")
            press("Save")
            assert(#saved == 1, "Save happens: " .. #saved)
            same({duel = {lp_player = {y = 12, hide = true, tint = "#FF8000", label = "ME"}}}, saved[1].members.ui)
        end)

        check("58e. Values: the duel's sizes stop where the game's do (161, 130, 400), as tests/pc/ui_config_test.c has them", function()
            -- tests/pc/ui_config_test.c sliding_ones_leave_the_screen pins UiConfig_ScaleMax: 161 for the LP
            -- halves (their reach at 161 is 64, the screen's), 130 for the FIELD box, 400 for the cursors (they
            -- do not slide). These are the editor's fields' highs: changing one side alone fails a test.
            -- The bounds line is cut to the field's width (the hint is long), so the high is asked of the
            -- field itself: one past it is not taken, it itself is.
            start()
            create_mod("My Mod 2!")
            open_group()
            for _, each in ipairs({{"The opponent's LP: size, percent", "lp_opponent", 161},
                                   {"Your LP: size, percent", "lp_player", 161},
                                   {"The field's name: size, percent", "field", 130},
                                   {"The hand's arrow: size, percent", "hand_cursor", 400},
                                   {"The hand pointing at a zone: size, percent", "field_cursor", 400}}) do
                for _, number in ipairs({each[3] + 1, each[3]}) do
                    local before = #saved
                    press("Duel screen") -- the list back from the top: reach's wheel turns from where it left it
                    reach(each[1])
                    local line
                    for _, t in ipairs(texts) do
                        if t.text:find("Percent of its size", 1, true) then line = t.text end
                    end
                    assert(line, each[1] .. ": the bounds line is drawn: " .. tostring(line))
                    type(tostring(number))
                    -- Not just "nothing was saved": the field took what was typed, while it is still open (Enter
                    -- and Done close the page). A number past the high is not taken, so the Save has nothing.
                    assert(has(tostring(number)), each[1] .. ": " .. number .. " reached the field")
                    key("enter")
                    press("Done")
                    press("Save")
                    if number > each[3] then
                        assert(#saved == before, each[1] .. ": " .. number .. " is past " .. each[3] .. " and not taken")
                    else
                        assert(#saved == before + 1, each[1] .. ": " .. number .. " is taken")
                        assert(saved[#saved].members.ui.duel[each[2]].scale == number,
                               each[1] .. " saved: " .. tostring(saved[#saved].members.ui.duel[each[2]].scale))
                    end
                    start() -- a fresh editor: the field is put back, and the next number is read from nothing
                    create_mod("My Mod 2!")
                    open_group()
                end
            end
        end)

        check("58f. Values: the LP's word keeps 15 bytes at most, cut on a letter's boundary", function()
            start()
            create_mod("My Mod 2!")
            open_group()
            reach("Your LP: its word")
            type("ABCDEFGHIJKLMNOP") -- 16 letters: 15 are kept
            press("Done")
            press("Save")
            assert(#saved == 1, "Save happens: " .. #saved)
            assert(saved[1].members.ui.duel.lp_player.label == "ABCDEFGHIJKLMNO",
                   "15 letters: " .. tostring(saved[1].members.ui.duel.lp_player.label))
            -- A two-byte letter: 16 of them are 32 bytes, and a cut must not split one.
            start()
            create_mod("My Mod 2!")
            open_group()
            reach("Your LP: its word")
            local word = string.rep("é", 16)
            type(word)
            press("Done")
            press("Save")
            local label = saved[1].members.ui.duel.lp_player.label
            assert(#label <= 15, "15 bytes at most: " .. #label)
            assert(utf8.len(label), "not cut inside a letter: " .. tostring(label))
            assert(word:sub(1, #label) == label, "a prefix of the word")
            -- numbers.lua's own cut (Numbers.label). A text of 15 bytes at most is kept byte for byte, even
            -- one that is no UTF-8: the game copies the bytes as they are (a lone \xE9 too).
            local Numbers = dofile(folder .. "numbers.lua")
            assert(Numbers.label("Mago\xE9") == "Mago\xE9", "a short broken text is kept")
            assert(Numbers.label("\xE9ABC") == "\xE9ABC", "a short broken text is kept, from its first byte")
            assert(Numbers.label("") == nil, "nothing is nil")
            assert(Numbers.label(nil) == nil and Numbers.label(5) == nil, "no string is nil")
            assert(Numbers.label("123456789012345") == "123456789012345", "15 bytes: whole")
            -- Too long: "abcdefghijklmn" is 14 bytes, then a two-byte letter's lead byte (\xC3) and a byte that
            -- is no continuation (\xFF), 16 in all. Cut at 15 bytes it must not end on \xC3.
            local broken = Numbers.label("abcdefghijklmn\xC3\xFF")
            assert(broken == "abcdefghijklmn", "the broken letter is not kept: " .. tostring(broken))
            assert(utf8.len(broken) and #broken <= 15, "a whole text, 15 bytes at most: " .. tostring(#broken))
            assert(Numbers.label(string.rep("é", 8)) == string.rep("é", 7), "8 two-byte letters: 7 kept")
            -- No valid prefix at all: the bytes cut to 15, never nil (nil would take the key away).
            local spanish = "\xE9ste es un nombre"
            assert(Numbers.label(spanish) == spanish:sub(1, 15), "no valid prefix: the bytes cut to 15")
        end)

        check("58g. Values: a \"hide\" of false or null turned on is saved true, off is false, reset takes it out", function()
            -- The yes's value and its write are numbers.lua's get/set (yes_change): a false or a null is No, and
            -- the mod's own; turning it on writes true, turning it off writes false (never a null), and
            -- "As the game has it" takes the key out. Every other key of the entry stays.
            local cases = {
                {name = "false", value = setmetatable({hide = false, y = 5, tint = "FF8000"}, {__order = {"hide", "y", "tint"}})},
                -- A null is a false marked in the table's metatable (editor_data.c push_json).
                {name = "null", value = setmetatable({hide = false, y = 5, tint = "FF8000"},
                                                     {__order = {"hide", "y", "tint"}, __null = {hide = true}})},
            }
            for _, case in ipairs(cases) do
                start({mods = {{name = "Old", folder = "old"}},
                       manifests = {old = {id = "mod", name = "Old", ui = {duel = {lp_player = case.value}, title = 1}}}})
                press("Old")
                open_group()
                local function entry() return saved[#saved].members.ui.duel.lp_player end
                reach("Your LP: hidden")
                press("No") -- on
                assert(has("Yes"), case.name .. ": turned on")
                key("escape")
                press("Save")
                -- `type` is this file's typing helper, not Lua's: rawequal proves the boolean.
                assert(rawequal(entry().hide, true), case.name .. ": true, a boolean")
                assert(entry().y == 5 and entry().tint == "FF8000" and saved[#saved].members.ui.title == 1, case.name .. ": the rest kept")
                reach("Your LP: hidden")
                press("Yes") -- off
                assert(has("No"), case.name .. ": turned off")
                key("escape")
                press("Save")
                assert(rawequal(entry().hide, false), case.name .. ": false, a boolean")
                local meta = getmetatable(entry())
                assert(not (meta and meta.__null and meta.__null.hide), case.name .. ": false, not a null")
                reach("Your LP: hidden")
                press("As the game has it") -- reset
                key("escape")
                press("Save")
                assert(entry().hide == nil and entry().y == 5 and entry().tint == "FF8000", case.name .. ": taken out, the rest kept")
            end
        end)

        check("58h. Values: a wrong-typed ui, duel, lp_player or tint opens, shows the game's, and is written over", function()
            -- What the editor reads of a wrong-typed value (numbers.lua value_at) is nothing: the rows show the
            -- game's defaults, but a tint that is a number is that colour (Numbers.color: 16744448 is "#FF8000"),
            -- and one that is a table is no colour at all. Written over (numbers.lua change): a value on the path
            -- that is no object is replaced by one, and what the object has beside the written key is kept as the
            -- file has it (a tint table stays).
            -- Whether a row is in sight, the wheel scrolling the list to it: the list is drawn a row at a time.
            local function see(name)
                for _ = 1, 40 do
                    if has(name) then return end
                    event({type = "wheel", x = 700, y = 400, wheel = -1})
                    show()
                end
                error("not in sight: " .. name)
            end
            -- The value a row shows: the text on the row's line (same middle) that is not its label (values.lua
            -- draws the label, then the value at the right of the same line).
            local function value_of(label)
                local row = has(label)
                assert(row, "no row: " .. label)
                local found
                for _, t in ipairs(texts) do
                    if t.middle == row.middle and t ~= row then found = t.text end
                end
                return found
            end
            local cases = {
                {name = "ui is a number", ui = 5, saved = {duel = {lp_player = {y = 12}}}},
                {name = "duel is a text", ui = {duel = "x"}, saved = {duel = {lp_player = {y = 12}}}},
                {name = "lp_player is a number", ui = {duel = {lp_player = 7}}, saved = {duel = {lp_player = {y = 12}}}},
                -- A tint that is a number is its colour; one that is a table is no colour (the game's white).
                {name = "a tint that is a number", ui = {duel = {lp_player = {tint = 16744448}}}, tint = "#FF8000",
                 saved = {duel = {lp_player = {tint = 16744448, y = 12}}}},
                {name = "a tint that is a table", ui = {duel = {lp_player = {tint = {}}}}, tint = "#FFFFFF",
                 saved = {duel = {lp_player = {tint = {}, y = 12}}}},
            }
            for _, case in ipairs(cases) do
                start({mods = {{name = "Old", folder = "old"}},
                       manifests = {old = {id = "mod", name = "Old", ui = case.ui}}})
                press("Old")
                open_group() -- no error, whatever "ui" is
                see("Your LP: up or down")
                local y_value = value_of("Your LP: up or down")
                assert(y_value and y_value:find("0", 1, true) and y_value:find("(not the mod's)", 1, true),
                       case.name .. ": y is the game's: " .. tostring(y_value))
                if case.tint then
                    see("Your LP: tint")
                    local tint_value = value_of("Your LP: tint")
                    assert(tint_value and tint_value:find(case.tint, 1, true), case.name .. ": the tint row says " ..
                           case.tint .. ": " .. tostring(tint_value))
                end
                press("Duel screen") -- the list from the top again
                reach("Your LP: up or down")
                type("12")
                key("enter")
                press("Done")
                press("Save")
                assert(#saved == 1, case.name .. ": Save happens: " .. #saved)
                same(case.saved, saved[1].members.ui, case.name .. ": ui")
            end
        end)

        check("58i. Values: a colour or a word the file has is retyped over, as a number is", function()
            -- The field opens with the file's value in it: what is typed replaces it (the number fields select
            -- their number whole), it is not put after it and cut at the field's max.
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old",
                                       ui = {duel = {lp_player = {tint = "FF8000", label = "ABCDEFGHIJKLMNO"}}}}}})
            press("Old")
            open_group()
            reach("Your LP: tint")
            type("00FF00")
            key("enter")
            press("Done")
            press("Save")
            assert(#saved == 1, "Save happens: " .. #saved)
            assert(saved[#saved].members.ui.duel.lp_player.tint == "#00FF00",
                   "the tint retyped: " .. tostring(saved[#saved].members.ui.duel.lp_player.tint))
            reach("Your LP: its word")
            type("XY")
            press("Done")
            press("Save")
            assert(saved[#saved].members.ui.duel.lp_player.label == "XY",
                   "the word retyped: " .. tostring(saved[#saved].members.ui.duel.lp_player.label))
        end)

        check("58j. Values: a colour or a word is retyped after a press of its field, as it is after the first focus", function()
            -- Escape leaves the field (main.lua's escape: the focused field is done), and a press on it gives
            -- it the focus back with its text selected (widgets.lua enter), so what is typed replaces it.
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old",
                                       ui = {duel = {lp_player = {tint = "FF8000", label = "ABCDEFGHIJKLMNO"}}}}}})
            press("Old")
            open_group()
            reach("Your LP: tint")
            key("escape")
            -- The field itself, on its row (the value's text is at the right of the label's line).
            local row = has("#FF8000")
            assert(row, "the tint is shown")
            event({type = "down", x = row.x, y = row.middle, button = 1})
            event({type = "up", x = row.x, y = row.middle, button = 1})
            show()
            type("00FF00")
            key("enter")
            press("Done")
            press("Save")
            assert(#saved == 1 and saved[1].members.ui.duel.lp_player.tint == "#00FF00",
                   "the tint retyped after a press: " .. tostring(#saved == 1 and saved[1].members.ui.duel.lp_player.tint))
            reach("Your LP: its word")
            key("escape")
            row = has("ABCDEFGHIJKLMNO")
            assert(row, "the word is shown")
            event({type = "down", x = row.x, y = row.middle, button = 1})
            event({type = "up", x = row.x, y = row.middle, button = 1})
            show()
            type("XY")
            press("Done")
            press("Save")
            assert(saved[#saved].members.ui.duel.lp_player.label == "XY",
                   "the word retyped after a press: " .. tostring(saved[#saved].members.ui.duel.lp_player.label))
        end)

        check("58k. Values: opening a field and closing it without typing writes nothing", function()
            -- What a file has but the screen does not set as it is (a picture's scale, a tint as a number or an odd
            -- text, a word too long) is kept as it is while nothing is typed: Done and Escape both write nothing.
            local cases = {
                {name = "a scale with a picture", row = "Your LP: size, percent", value = {scale = 180, image = "x.png"},
                 shown = {scale = "180"}},
                {name = "a tint as a number", row = "Your LP: tint", value = {tint = 16744448}, shown = {tint = "#FF8000"}},
                {name = "a tint as a text", row = "Your LP: tint", value = {tint = " 12345"}, shown = {tint = "#FFFFFF"}},
                -- The row's value may be fitted to its width: the first letters are enough.
                {name = "a word of 20 letters", row = "Your LP: its word", value = {label = string.rep("W", 20)},
                 shown = {label = "WWWWW"}},
                -- x past the game's range: the game keeps the default (ui_config.c int_member), so the row shows
                -- the game's 0, not the file's 500 -- and opening and closing it writes nothing.
                {name = "an x past its range", row = "The hand's arrow: across", element = "hand_cursor", value = {x = 500},
                 shown = {x = "0"}, game = true},
            }
            for _, case in ipairs(cases) do
                for _, done in ipairs({"Done", "escape"}) do
                    local entry = {[case.element or "lp_player"] = case.value}
                    start({mods = {{name = "Old", folder = "old"}},
                           manifests = {old = {id = "mod", name = "Old", ui = {duel = entry}}}})
                    press("Old")
                    open_group()
                    press("Duel screen")
                    -- First what the row shows of the file's value, without opening it: the wheel scrolls to it
                    -- (as 58h's see does, it presses nothing).
                    for _ = 1, 40 do
                        if has(case.row) then break end
                        event({type = "wheel", x = 700, y = 400, wheel = -1})
                        show()
                    end
                    assert(has(case.row), case.name .. ": the row is in view")
                    for key, shown in pairs(case.shown) do
                        local row = has(case.row)
                        local value
                        for _, t in ipairs(texts) do
                            if t.middle == row.middle and t ~= row then value = t.text end
                        end
                        assert(value and value:find(shown, 1, true),
                               case.name .. ": " .. key .. " shows " .. shown .. ": " .. tostring(value))
                        -- A value the game refuses (out of its range): shown as the game's, not the mod's.
                        if case.game then
                            assert(value:find("(not the mod's)", 1, true),
                                   case.name .. ": " .. key .. " is the game's: " .. tostring(value))
                        end
                    end
                    -- Then opened and closed with nothing typed: nothing is written, so nothing changed.
                    -- A row drawn last may be cut by the list's bottom (widgets.lua's W:list clips it), and a
                    -- press on the cut part lands outside: the wheel turns once more and the row is pressed
                    -- again, until the page opens.
                    for _ = 1, 40 do
                        reach(case.row)
                        if has("Done") then break end
                        event({type = "wheel", x = 700, y = 400, wheel = -1})
                        show()
                    end
                    assert(has("Done"), case.name .. ", " .. done .. ": the number's page is open")
                    if done == "Done" then press("Done")
                    else
                        -- The field first, then the page (values.lua's back) -- and no further: another Escape
                        -- would leave the mod screen altogether.
                        key("escape")
                        if has("Done") then key("escape") end
                    end
                    assert(not has("Done"), case.name .. ", " .. done .. ": the page is closed")
                    assert(not project_unsaved(), case.name .. ", " .. done .. ": nothing is saved")
                    assert(#saved == 0, case.name .. ", " .. done .. ": nothing is saved: " .. #saved)
                end
            end
        end)

        check("58l. Values: a yes row opens no text field (no keyboard), a colour row does", function()
            -- The keyboard follows main.lua's text_focus() (app.w:focused() ~= nil), and the C asks it right
            -- after each event (sdl.c panel_after), before the next draw -- where W:finish would clear a
            -- focus no widget took. So it is read here before any show(), after raw down/up events on the row.
            start()
            create_mod("My Mod 2!")
            open_group()
            local function tap_row(name)
                local row = has(name)
                assert(row, "no row: " .. name)
                event({type = "down", x = row.x, y = row.middle, button = 1})
                event({type = "up", x = row.x, y = row.middle, button = 1})
            end
            for _ = 1, 40 do
                if has("Your LP: hidden") then break end
                event({type = "wheel", x = 700, y = 400, wheel = -1})
                show()
            end
            tap_row("Your LP: hidden")
            assert(text_focus() == false, "a yes page has no field: " .. tostring(text_focus()))
            key("escape")
            show()
            for _ = 1, 40 do
                if has("Your LP: tint") then break end
                event({type = "wheel", x = 700, y = 400, wheel = -1})
                show()
            end
            tap_row("Your LP: tint")
            assert(text_focus() == true, "a colour page has a field: " .. tostring(text_focus()))
        end)

        check("58b. Values: a file's other keys stay, whole, as a number changes, a yes is turned on and reset", function()
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old",
                                       ui = {title = "kept", duel = {lp_player = {y = 5, tint = "ff8000", image = "a.png", odd = 1},
                                                                    other = {1}}}}}})
            press("Old")
            open_group()
            reach("Your LP: up or down")
            type("7")
            key("enter")
            press("Done")
            press("Save")
            same({title = "kept", duel = {lp_player = {y = 7, tint = "ff8000", image = "a.png", odd = 1}, other = {1}}},
                 saved[#saved].members.ui)
            reach("Your LP: hidden")
            press("No")
            key("escape")
            press("Save")
            same({title = "kept", duel = {lp_player = {y = 7, hide = true, tint = "ff8000", image = "a.png", odd = 1}, other = {1}}},
                 saved[#saved].members.ui)
            reach("Your LP: hidden")
            press("As the game has it")
            key("escape")
            press("Save")
            same({title = "kept", duel = {lp_player = {y = 7, tint = "ff8000", image = "a.png", odd = 1}, other = {1}}},
                 saved[#saved].members.ui)
        end)

        check("58c. Values: what is no colour, or a number out of its bounds, writes nothing, and the hint says why", function()
            start()
            create_mod("My Mod 2!")
            open_group()
            for _, text in ipairs({"12", "GGGGGG", "#12345"}) do
                reach("Your LP: tint")
                type(text)
                local said = has_part("Six of 0-9 and A-F")
                assert(said, text .. " is no colour: " .. tostring(said and said.text))
                press("Done")
            end
            reach("Your LP: up or down")
            type("500")
            key("enter")
            local said = has_part("-300 to 300")
            assert(said, "the bounds are said: " .. tostring(said and said.text))
            press("Done")
            press("Save")
            assert(#saved == 0, "nothing is written: " .. #saved)
        end)

        check("58d. Values: at 1600x720 with touch 90 and at 640x480, the duel's rows and each field are inside", function()
            local function inside(width, height, where)
                texts = {}
                draw(width, height)
                for _, t in ipairs(texts) do
                    -- A row cut by its list's edge is drawn clipped (widgets.lua's W:list): only rows in the window count.
                    if t.middle >= 0 and t.middle <= height then
                        assert(t.x >= 0, where .. ": a text starts left of the window: " .. t.text)
                        assert(t.x + ui.text_width(t.text) <= width + 1,
                               where .. ': "' .. t.text .. '" is past the window: ' .. (t.x + ui.text_width(t.text)) .. " past " .. width)
                    end
                    -- Below the bottom too: a list draws its last row partly when its top is inside
                    -- (widgets.lua's W:list), clipped at the list's bottom -- that is fine -- but a row whose
                    -- top is at or past the window's bottom is not in it at all. The row's height as
                    -- widgets.lua has it (row_height), at the size drawn.
                    local row = math.max(28 * ui.unit, ui.touch)
                    if t.middle - row // 2 >= height then
                        assert(false, where .. ': "' .. t.text .. '" starts below the window: ' .. (t.middle - row // 2) ..
                               " past " .. height)
                    end
                end
            end
            for _, size in ipairs({{1600, 720, 2, 90}, {640, 480, 1, 0}}) do
                local width, height, unit, touch = size[1], size[2], size[3], size[4]
                local where = width .. "x" .. height .. ", touch " .. touch .. ": "
                -- Pressed at the usual size, as 54g's phone(): the widgets are laid out where the press is
                -- drawn (960x720, unit 1), and only the look is at this size.
                ui.unit, ui.touch = 1, 0
                start()
                create_mod("My Mod 2!")
                tab("Values")
                -- The groups are the left list: the wheel goes on its first row, inside it.
                local groups = has("Duel")
                for _ = 1, 40 do
                    if has("Duel screen") then break end
                    event({type = "wheel", x = groups.x + 20 * ui.unit, y = groups.middle, wheel = -1})
                    show()
                end
                press("Duel screen")
                -- Draws at this size, then back to the usual one, for the next press.
                local function look(what)
                    ui.unit, ui.touch = unit, touch
                    local ok, why = pcall(inside, width, height, where .. what)
                    ui.unit, ui.touch = 1, 0
                    show()
                    if not ok then error(why, 0) end
                end
                look("the rows")
                -- The group is pressed again before each row: it brings its numbers back from the top. Escape
                -- would not: with a number's field focused it only takes the focus (main.lua's escape), and the
                -- page stays drawn (values.lua's open), so the wheel would land on the page and not the list.
                for _, row in ipairs({"Your LP: up or down", "Your LP: hidden", "Your LP: tint", "Your LP: its word"}) do
                    press("Duel screen")
                    reach(row)
                    look(row)
                end
            end
            ui.unit, ui.touch = 1, 0
        end)
    end)()

    check("53e. the Fusions picker's row of the longest own name fits at 640x480 and 1600x720 with touch 90", function()
        -- The longest name a card can have (the name field's 40), in the picker's row and in a table row with it.
        local long = string.rep("W", 40)
        for _, size in ipairs({{640, 480, 1, 90}, {1600, 720, 2, 90}}) do
            local width, height, unit, touch = size[1], size[2], size[3], size[4]
            local where = width .. "x" .. height .. ", touch " .. touch .. ": "
            ui.unit, ui.touch = 1, 0
            start({mods = {{name = "Old", folder = "old"}},
                   manifests = {old = {id = "mod", name = "Old", cards = {{copy = 7, id = "ding", name = long}},
                                       fusions = {{with = {723, 5}, result = 9}}}}})
            press("Old")
            press("Fusions")
            press("First card")
            assert(has("+  " .. long), "the own card is listed")
            local ok, why = pcall(function()
                texts, fills = {}, {}
                ui.unit, ui.touch = unit, touch
                draw(width, height)
                for _, t in ipairs(texts) do
                    local room = width - t.x
                    for _, f in ipairs(fills) do
                        -- A fill one unit wide is a focused field's caret, not the text's container.
                        if f.w > ui.unit and f.y <= t.middle and t.middle < f.y + f.h and f.x <= t.x and t.x < f.x + f.w then
                            room = f.x + f.w - t.x
                        end
                    end
                    assert(t.x >= 0, where .. "a text starts left of the window")
                    assert(ui.text_width(t.text) <= room + 1,
                           where .. '"' .. t.text .. '" is wider than its room: ' .. ui.text_width(t.text) .. " past " .. room)
                end
            end)
            ui.unit, ui.touch = 1, 0
            if not ok then error(why, 0) end
        end
    end)
end

picture_tests()
added_tests()
naming_tests()

check("41. a trap that destroys an attacker has the highest ATK it stops", function()
    local names = dofile(folder .. "names.lua")
    local count = cards.count
    cards.count, card_types[681], card_types[4] = 722, names.trap_type, names.trap_type
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("004  Card 4")
        assert(has("Effect") and not has("Stops to"), touch .. ": another trap has none")
        press("Search a name or number")
        type("681")
        key("enter")
        press("681  Card 681")
        press("500 ATK")
        type("1800")
        assert((has("1800").middle == has("681").middle) == (touch > 0), touch .. ": as it is typed, above a finger's keyboard")
        key("enter")
        press("Save")
        assert(saved[1].cards[681].trap_threshold == 1800, touch .. ": saved")
        press("1800")
        key("backspace")
        key("enter")
        assert(has("500 ATK"), touch .. ": emptied, the disc's")
        press("Save")
        assert(next(saved[2].cards[681]) == nil, touch .. ": and nothing is written")
    end
    ui.touch, cards.count, card_types[681], card_types[4] = 0, count, nil, names.equip_type
end)

check("42. what an equip adds is typed on its card, a minus too", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        assert(not has("Adds ATK"), touch .. ": a monster adds none")
        press("004  Card 4")
        assert(has("Adds ATK") and has("500"), touch .. ": the disc's")
        press_beside("Adds DEF")
        type("-2-00x")
        key("backspace")
        assert((has("-2-0").middle == has("Search a name or number").middle) == (touch > 0), touch .. ": as it is typed")
        key("enter")
        assert(has("500") and not has("changed"), touch .. ": which is no number")
        press_beside("Adds DEF")
        type("-200")
        key("enter")
        assert(has("-200") and has("500") and has("changed"), touch .. ": a minus")
        press("Save")
        local step = saved[1].equips.steps[1]
        assert(step.card == 4 and step.points[1] == 500 and step.points[2] == -200, touch .. ": saved")
        press("As on the disc")
        assert(not has("-200") and not has("changed"), touch .. ": as on the disc")
    end
    ui.touch = 0
end)

-- The saved effects of card 1, after a press of Save.
local function saved_effects()
    press("Save")
    return saved[#saved].cards[1] and saved[#saved].cards[1].monster_effects
end

check("43. a monster's effects are added, opened, given their values and put in order", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Effects, frame, text")
        press("No effects")
        assert(has("None of this mod's") and not project_unsaved(), touch .. ": none, and looking changes nothing")
        press("Add")
        assert(has("When") and has("On summon") and has("Do"), touch .. ": a new one opens, with its lines")
        press("When")
        assert(has("While face up"), touch .. ": the occasions")
        press("While face up")
        assert(has("Do") and has("While face up") and has("Conditions"), touch .. ": picked, and its lines are others")
        press("ATK")
        assert(has("-9999 to 9999"), touch .. ": a number")
        type("-300")
        key("enter")
        press("-300")
        type("10000")
        key("enter")
        assert(has("-300") and not has("10000"), touch .. ": one past its bounds is not taken")
        press("Done")
        assert(has("-300"), touch .. ": given")
        press("Done")
        assert(has("Add") and has_part("-300") and has("While face up"), touch .. ": the list says it in words, and when")
        local effect = saved_effects()[1]
        assert(getmetatable(effect).__order[1] == "when", touch .. ": written with its when first")
        assert(effect.when == "face_up" and effect["do"] == "boost" and effect.attack == -300, touch .. ": saved")
        press("Add")
        press("Done")
        press("Up")
        effect = saved_effects()
        assert(#effect == 2 and effect[1].when == "summon" and effect[2].when == "face_up", touch .. ": in another order")
        press("Remove")
        effect = saved_effects()
        assert(#effect == 1 and effect[1].when == "face_up", touch .. ": the first taken out")
        for _ = 2, 8 do press("Add") press("Done") end
        press("Add")
        assert(has("Add") and #saved_effects() == 8, touch .. ": eight at most")
        press("Done")
        assert(has("8 effects") and has("Tags"), touch .. ": the pane before says how many")
    end
    ui.touch = 0
end)

check("43b. an effect of the file that is changed keeps its members, their order and its nulls", function()
    local meta = {__order = {"do", "mine", "when", "attack"}, __null = {mine = true}}
    local effect = setmetatable({["do"] = "boost", mine = false, when = "summon", attack = 100}, meta)
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", cards = {{replace = "Card 1",
        monster_effects = setmetatable({effect, {when = "never"}}, {__list = true})}}}}})
    press("Old")
    press("Effects, frame, text")
    press("2 effects")
    assert(has("the game leaves it out"), "one it does not take")
    press("Change")
    press("ATK")
    type("200")
    key("enter")
    local saved_ = saved_effects()
    assert(saved_[1].attack == 200 and saved_[1].mine == false and getmetatable(saved_[1]) == meta, "as the file has it")
    assert(saved_[2].when == "never" and effect.attack == 100, "the other too, and the file's own is not written over")
end)

check("44. the conditions of an effect, Escape through the panes, and none whatever another mod gives", function()
    start()
    create_mod("My Mod 2!")
    press("Effects, frame, text")
    press("No effects")
    press("None at all")
    assert(#saved_effects() == 0 and has("None, whatever another mod gives it"), "an empty list")
    press("Leave another mod's")
    assert(saved_effects() == nil, "and nothing said")
    press("Add")
    press("When")
    press("While face up")
    press("Conditions")
    assert(has("Always: it has no condition"), "none yet")
    press("Add")
    press("Type")
    press("If player's LP lower than opponent's")
    press("Done")
    assert(has("Only while"), "back in the conditions")
    local effect = saved_effects()[1]
    assert(#effect.conditions == 1 and effect.conditions[1].type == "lower_lp", "saved")
    for _ = 1, 3 do key("escape") end
    assert(has("Tags") and has("Done"), "Escape goes out pane by pane, to the one it came from")
    press_beside("Effects")
    assert(has("Add") and has("Change"), "in again")
    press("002  Card 2")
    assert(has("Type") and not has("Add"), "another card shuts it")
end)

check("45. the game's numbers: typed, out of their bounds, taken out, and by duelist", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Values")
        assert(has("Starting LP") and has("8000  (not the mod's)") and has("Not set  (not the mod's)"), touch .. ": the game's")
        press("Starting LP")
        assert(has("8000") and has_part("1 to 65535"), touch .. ": its bounds")
        type("12000")
        key("enter")
        press("Done")
        assert(has("12000") and has_part("12000  (not"), touch .. ": the mod's, and what goes by it")
        press("Starting LP")
        type("70000")
        key("enter")
        assert(has("12000"), touch .. ": past the most is not taken")
        press("Done")
        press("Save")
        assert(saved[1].members.limits.life_points == 12000, touch .. ": saved")
        press("LP by duelist")
        press("Every duelist: its LP")
        type("500")
        key("enter")
        key("escape")
        press("Simon Muran: its LP")
        type("9000")
        key("enter")
        press("Done")
        press("Save")
        local life = saved[2].members.limits.life_points
        assert(life.start == 12000 and life.duelists.all == 500 and life.duelists["Simon Muran"] == 9000, touch .. ": by duelist")
        press("Duel")
        press("Starting LP")
        press("As the game has it")
        press("Done")
        press("Save")
        assert(saved[3].members.limits.life_points.start == nil and saved[3].members.limits.life_points.duelists.all == 500, touch .. ": taken out")
    end
    ui.touch = 0
end)

check("45b. a window too narrow for the tabs has More for the next ones, and back to the first", function()
    start()
    create_mod("My Mod 2!")
    assert(has("Cards") and has("Mod") and not has("More"), "all in a wide one")
    local function narrow() texts = {} draw(480, 720) end
    narrow()
    assert(has("Cards") and has("More") and not has("Mod"), "those that fit")
    local seen = {}
    for page = 1, 5 do
        local here = 0
        for _, title in ipairs({"Cards", "Drops", "Decks", "Fusions", "Equips", "Rituals", "Duelists", "Starter", "Packs", "Tower", "Map", "Stars", "Values", "Mod"}) do
            local tab = has(title)
            if tab and tab.middle < 100 then
                seen[title], here = true, here + 1
                assert(tab.x + 8 * #title <= 480, title .. " is whole")
            end
        end
        assert(here > 0, "page " .. page .. " has tabs")
        local more = has("More")
        event({type = "down", x = more.x, y = more.middle, button = 1})
        event({type = "up", x = more.x, y = more.middle, button = 1})
        narrow()
    end
    local count = 0
    for _ in pairs(seen) do count = count + 1 end
    assert(count == 14, "each is in one of the pages: " .. count)
end)

check("46. starter decks and pools: made, filled, weighed, copied and removed", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Starter")
        assert(has("A new game deals the disc's starter deck") and not project_unsaved(), touch .. ": none")
        press("New deck")
        assert(has_part("0 of 40 cards") and has("not dealt"), touch .. ": an empty one")
        press("Add a card")
        type("Kuriboh")
        key("enter")
        type("37")
        assert(has("37"), touch .. ": its copies as they are typed")
        if touch > 0 then assert(not has("Name"), "the line typed in is the first") end
        key("enter")
        press("Add a card")
        type("Card 2")
        press("002  Card 2")
        type("3")
        key("enter")
        assert(has("deck") and has_part("Kuriboh: Build Deck takes"), touch .. ": forty, and the warning")
        press("Save")
        local deck = saved[1].members.starter[1]
        assert(deck.Kuriboh == 37 and deck["Card 2"] == 3 and deck.name == "Deck 1", touch .. ": saved")
        press("New pool")
        press_beside("Draws")
        type("12")
        key("enter")
        press("Add a card")
        type("Kuriboh")
        key("enter")
        type("5")
        key("enter")
        assert(has_part("The pools draw 12 of 40") and has("draws 12"), touch .. ": the pools' sum")
        press("Copy")
        press("Remove pool")
        press("Save")
        assert(#saved[2].members.starter_pools == 1 and saved[2].members.starter_pools[1].cards.Kuriboh == 5, touch .. ": the copy removed")
    end
    ui.touch = 0
end)

check("47. Guardian Stars: a new one named, its bonuses, and the card's list by the mod's names", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        press("Stars")
        press("The disc's two cycles")
        assert(has("Default bonus") and has("Kept") and not project_unsaved(), touch .. ": what goes for all")
        press("Mars")
        assert(has_part("+500   attacked by it -500"), touch .. ": the disc's")
        texts = {}
        draw(1000, 330) -- a low window, as a phone's: the new one is brought in sight
        local new = has("New star")
        event({type = "down", x = new.x, y = new.middle, button = 1})
        event({type = "up", x = new.x, y = new.middle, button = 1})
        texts = {}
        draw(1000, 330)
        local low
        for _, t in ipairs(texts) do if t.text == "Star 11" and t.x < 300 and t.middle < 330 then low = t end end
        assert(low, touch .. ": the new one in sight")
        show()
        press("Star 11")
        press_beside("Name")
        key("end")
        for _ = 1, 7 do key("backspace") end
        type("Fire")
        key("enter")
        assert(has("Fire") and has("new"), touch .. ": named")
        press("Attacking Mars")
        type("900")
        if touch > 0 then assert(not has("Name"), "the line typed in is the first") end
        key("enter")
        assert(has("+900   attacked by it -900"), touch .. ": both ways")
        press("Both ways")
        press("Attacking Mars")
        type("-100")
        key("enter")
        assert(has("-100   attacked by it -900"), touch .. ": one way")
        press("Save")
        local section = saved[1].members.guardian_stars
        assert(section.stars[1].id == 11 and section.stars[1].name == "Fire" and #section.matchups == 2, touch .. ": saved")
        press("Cards")
        press(dofile(folder .. "names.lua").stars[1])
        assert(has("Fire"), touch .. ": in the list of a card's stars")
        press("Fire")
        press("Save")
        assert(saved[2].cards[1].stars[1] == 11, touch .. ": by its number")
        press("Stars")
        press("Fire")
        press("Remove star")
        press("Save")
        assert(saved[3].members.guardian_stars == false, touch .. ": taken away")
        press("Cards")
        press("Star 11 (not set)")
        key("down")
        key("enter")
        assert(not project_unsaved() and has("Star 11 (not set)"), touch .. ": a card keeps it until another is chosen")
    end
    ui.touch = 0
end)

check("47b. stars: an icon, chosen, its colours, taken out", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function answer(path)
            event({type = "picture", card = "x", path = path})
            show()
        end
        local function drops(path)
            local n = 0
            for _, each in ipairs(dropped) do if each.path == path then n = n + 1 end end
            return n
        end
        tab("Stars")
        press("Mars")
        press("Icon...")
        assert(has("The disc's own") and not has("Colours: the stars'"), touch .. ": none")
        press("Choose...")
        assert(chosen[#chosen].card == "star-1", touch .. ": asked for by its number")
        answer("images/a.png")
        assert(has("images/a.png") and pictures[#pictures].source == "images/a.png", touch .. ": shown")
        press("Colours: the stars'")
        assert(has("Colours: its own"), touch .. ": its own colours")
        press("Save")
        local stars = saved[1].members.guardian_stars.stars
        assert(#stars == 1 and stars[1].id == 1 and stars[1].icon == "images/a.png" and stars[1].palette == "own", touch .. ": saved")
        assert(drops("images/a.png") == 0, touch .. ": and its file kept")
        press("Done")
        press("New star")
        press("Icon...")
        assert(has("A plain disc"), touch .. ": a new one's")
        press("Choose...")
        press("Done")
        press("Remove star")
        answer("images/late.png")
        assert(drops("images/late.png") == 1 and not has("Star 11"), touch .. ": it was gone")
        press("Mars")
        press("Icon...")
        press("Take out")
        press("Save")
        assert(saved[2].members.guardian_stars == false and drops("images/a.png") == 1, touch .. ": nothing is left of it")
    end
    ui.touch = 0
end)

check("48. packs: made, named, priced, filled, a second rarity, and moved", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        local function tab(name) while not has(name) do press("More") end press(name) end
        tab("Packs")
        assert(has_part("sells no packs") and not project_unsaved(), touch .. ": none")
        press("New")
        assert(has("left out") and has_part("It has no cards"), touch .. ": one with no cards")
        press("Price in starchips")
        assert(has_part("0 to 999999"), touch .. ": its bounds")
        type("250")
        key("enter")
        press("250")
        type("-1")
        key("enter")
        press("Done")
        assert(has("1"), touch .. ": a minus is no digit of a price")
        press("Cards a pack")
        type("41")
        key("enter")
        press("Done")
        assert(has("5  (the game's)") and not has("41"), touch .. ": past the most is not taken")
        press("Price in starchips")
        type("250")
        key("enter")
        press("Done")
        assert(has("250"), touch .. ": priced")
        for _ = 1, 9 do event({type = "wheel", x = 700, y = 500, wheel = -1}) end -- under a finger's window
        show()
        press("Its cards")
        press("Add a card")
        type("Kuriboh")
        key("enter")
        type("30")
        if touch > 0 then assert(not has("Odds"), "the line typed in is the first") end
        key("enter")
        assert(has("30  100.0%"), touch .. ": its weight and chance")
        press("Done")
        assert(not has("left out"), touch .. ": sold")
        press("Save")
        local pack = saved[1].members.packs[1]
        assert(pack.id == "pack-1" and pack.price == 250 and pack.cards.Kuriboh == 30, touch .. ": saved")
        press("Copy")
        press("Up")
        press("Save")
        assert(saved[2].members.packs[1].id == "pack-1-copy", touch .. ": copied and moved")
        press("Remove")
        press("Name")
        key("end")
        type("!")
        key("enter")
        key("escape")
        press("Save")
        assert(#saved[3].members.packs == 1 and saved[3].members.packs[1].name == "Pack 1!" and saved[3].members.packs[1].id == "pack-1", touch .. ": renamed")
    end
    ui.touch = 0
end)

check("48b. packs: the picture, chosen, shown whole, taken out", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        local colors = dofile(folder .. "widgets.lua").colors
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function drops(path)
            local n = 0
            for _, each in ipairs(dropped) do if each.path == path then n = n + 1 end end
            return n
        end
        local function answer(path)
            event({type = "picture", card = "pack-pack-1", path = path})
            show()
        end
        tab("Packs")
        press("New")
        press("Save")
        assert(not has("Its picture is shown") and has("A card's art  (the game's)"), touch .. ": none at first")
        assert(has("Price in starchips") and has("Cards a pack") and has("Times one save may buy it"), touch .. ": the other lines are there")

        press("Picture")
        assert(button_of("Take out").color == colors.disabled, touch .. ": nothing to take out")
        choose_why = "a file is being chosen already"
        press("Choose...")
        choose_why = nil
        assert(chosen[#chosen].card == "pack-pack-1", touch .. ": asked for by the pack's id")
        assert(has_part("a file is being chosen already") and not project_unsaved(), touch .. ": refused, and said")

        press("Choose...")
        answer("images/a.png")
        assert(has("images/a.png") and pictures[#pictures].source == "images/a.png", touch .. ": shown and drawn")
        picture_fails["images/a.png"] = "not a PNG"
        show()
        assert(has("not a PNG"), touch .. ": why it cannot be drawn")
        picture_fails["images/a.png"] = nil
        press("Choose...")
        answer("images/b.png")
        assert(has("images/b.png") and pictures[#pictures].source == "images/b.png", touch .. ": another in its place")
        press("Done")
        assert(has("images/b.png") and has("In a card's frame  (the game's)"), touch .. ": both lines")
        press("Its picture is shown")
        assert(has("Whole"), touch .. ": whole")
        press("Save")
        local pack = saved[2].members.packs[1]
        assert(pack.image == "images/b.png" and pack.image_style == "full", touch .. ": saved")
        assert(drops("images/a.png") == 1 and drops("images/b.png") == 0, touch .. ": only the file no pack names is dropped")

        -- A card's picture asked for after a pack's, whose chooser was cancelled, goes to the card.
        press("Picture")
        press("Choose...")
        press("Done")
        press("Cards")
        press("001  Card 1")
        press("Effects, frame, text")
        press("The disc's")
        press("Choose...")
        event({type = "picture", card = 1, path = "images/one.png"})
        show()
        press("Save")
        assert(saved[3].cards[1].art == "images/one.png" and drops("images/b.png") == 0, touch .. ": a card's")

        tab("Packs")
        press("Picture")
        press("Take out")
        press("Done")
        assert(not has("Its picture is shown"), touch .. ": its line goes too")
        press("Save")
        pack = saved[4].members.packs[1]
        assert(pack.image == nil and pack.image_style == nil and drops("images/b.png") == 1, touch .. ": taken out")

        -- The answer finds the pack where it is by then, or gone.
        press("Picture")
        press("Choose...")
        press("Done")
        press("New")
        press("Up")
        answer("images/c.png")
        press("Save")
        local packs = saved[5].members.packs
        assert(packs[1].id == "pack-2" and packs[1].image == nil and packs[2].image == "images/c.png", touch .. ": of the pack asked for")
        press("Pack 1")
        press("Picture")
        press("Choose...")
        press("Done")
        press("Remove")
        answer("images/d.png")
        press("Save")
        packs = saved[6].members.packs
        assert(#packs == 1 and packs[1].image == nil and drops("images/d.png") == 1, touch .. ": the pack is gone, the file goes too")
        assert(drops("images/c.png") == 1, touch .. ": and the removed pack's")
    end
    ui.touch = 0
end)

check("48c. packs of a file written by hand: an id twice, and a picture that is no path", function()
    local list = {{name = "Rare Pack", cards = {["7"] = 1}}, {name = "Rare Pack", cards = {["7"] = 1}, image = 12, image_style = "full"}}
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {id = "mod", name = "Old", packs = setmetatable(list, {__list = true})}}})
    press("Old")
    while not has("Packs") do press("More") end
    press("Packs")
    local second
    for _, t in ipairs(texts) do if t.text == "Rare Pack" and (not second or t.x == second.x and t.middle > second.middle) then second = t end end
    event({type = "down", x = second.x, y = second.middle, button = 1})
    event({type = "up", x = second.x, y = second.middle, button = 1})
    show()
    assert(has_part("Another pack has its id") and not has("Its picture is shown"), "the second, with no picture to show whole")
    press("Picture")
    press("Choose...")
    event({type = "picture", card = "pack-rare-pack", path = "images/a.png"})
    show()
    assert(has("images/a.png"), "on the pack it was chosen for")
    press("Save")
    local packs = saved[1].members.packs
    assert(packs[1].image == nil and packs[2].image == "images/a.png", "and saved there")
end)

check("48e. decks and duelists: how strong the AI plays for an opponent", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        local levels = setmetatable({Nobody = "hard", Teana = setmetatable({deck_window = 9, level = "easy"}, {__order = {"deck_window", "level"}}),
            a = 40, all = "beginner"}, {__order = {"Nobody", "Teana", "a", "all"}})
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", ai_levels = levels, duelists = setmetatable({
                   {id = "a", copy = "Simon Muran", name = "Dark Simon"}, {id = "b", copy = "Teana", name = "Dark Teana"}}, {__list = true})}}})
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function saves(what)
            press("Save")
            assert(not project_unsaved(), touch .. ": saved, " .. what)
            return saved[#saved].members.ai_levels
        end
        press("Old")
        tab("Decks")
        press("Simon Muran")
        press("AI strength...")
        assert(has("Not said by this mod") and has("all: beginner"), touch .. ": none of its own, and what stands for all")
        press("Hard")
        assert(not has("AI strength...") and has("hard"), touch .. ": the list of opponents says it")
        -- With it open the next opponent is a press away. Single settings stay, and are named.
        press("Teana")
        assert(has("Kept as they are: deck_window"), touch .. ": what the screen does not edit")
        press("Expert")
        press("Dark Simon")
        for _, t in ipairs(texts) do -- its number on the right, not the one in the list of opponents
            if t.text == "40" and t.x > 400 then
                event({type = "down", x = t.x, y = t.middle, button = 1})
                event({type = "up", x = t.x, y = t.middle, button = 1})
                break
            end
        end
        show()
        type("7")
        if touch > 0 then key("enter") end -- the keyboard gone, the rest is there again
        local now = saves("the three")
        assert(now["Simon Muran"] == "hard" and now.Teana.level == "expert" and now.Teana.deck_window == 9 and now.a == 7, touch .. ": written")
        assert(now.Nobody == "hard" and now.all == "beginner" and levels.a == 40, touch .. ": the rest as it was")
        press("Original")
        assert(saves("the disc's").a == "original", touch .. ": the disc's AI")
        press("Teana")
        press("Not said by this mod")
        now = saves("none")
        assert(now.Teana.level == nil and now.Teana.deck_window == 9, touch .. ": its settings are left")
        press("Simon Muran")
        press("Not said by this mod")
        assert(saves("none")["Simon Muran"] == nil, touch .. ": and an entry of a word goes")
        press("Done")
        assert(has("AI strength..."), touch .. ": left")
        -- The Duelists tab: the mod's own, and an entry that goes with its duelist.
        tab("Duelists")
        press("b  Dark Teana")
        press("AI strength...")
        press("Normal")
        press("Done")
        assert(has("AI: normal..."), touch .. ": on its row")
        now = saves("an added one")
        assert(now.b == "normal" and now.a == "original", touch .. ": by its id")
        press("Remove")
        now = saves("one gone")
        assert(now.b == nil and now.a == "original" and now.Nobody == "hard", touch .. ": only its own entry goes")
    end
    -- A level under the name that a duelist has goes along with a new name: an own one's under its id, one in the place of the
    -- disc's under the disc's name.
    ui.touch = 0
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {id = "mod", name = "Old", ai_levels = setmetatable({["Dark Simon"] = "hard", ["Tea"] = {level = "easy", blind_risk = 5}, Jono = 33,
               ["DARK simon"] = "easy"}, {__order = {"Dark Simon", "Tea", "Jono", "DARK simon"}}), duelists = setmetatable({
               {id = "a", copy = "Simon Muran", name = "Dark Simon"}, {id = "t", replace = "Teana", name = "Tea"}}, {__list = true})}}})
    press("Old")
    while not has("Duelists") do press("More") end
    press("Duelists")
    press("a  Dark Simon")
    assert(has("AI: hard..."), "by its name")
    press("Dark Simon")
    type("2")
    assert(has("AI: hard..."), "and with the new one")
    press("t  Tea")
    press("Tea")
    type("Jono")
    press("Save")
    local now = saved[#saved].members.ai_levels
    assert(now.a == "hard" and now["Dark Simon"] == nil and now["DARK simon"] == nil, "under its id")
    assert(now.Teana.level == "easy" and now.Teana.blind_risk == 5 and now.Tea == nil and now.Jono == 33, "under the disc's name, and Jono's")
    -- Of several entries for one opponent the last that is read counts; a level set here leaves that one alone.
    start({mods = {{name = "Old", folder = "old"}},
           manifests = {old = {id = "mod", name = "Old", ai_levels = setmetatable({["1"] = "easy", ["Simon Muran"] = "normal", ["simon muran"] = 12},
               {__order = {"simon muran", "1", "Simon Muran"}})}}})
    press("Old")
    while not has("Decks") do press("More") end
    press("Decks")
    press("Simon Muran")
    assert(has("AI: 12..."), "the last that is read")
    press("AI: 12...")
    press("Expert")
    press("Save")
    now = saved[#saved].members.ai_levels
    assert(now["simon muran"] == "expert" and now["1"] == nil and now["Simon Muran"] == nil, "one entry")
    -- One that is not an object is shown to be edited in the file, and is not touched.
    start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {id = "mod", name = "Old", ai_levels = "hard"}}})
    press("Old")
    while not has("Decks") do press("More") end
    press("Decks")
    press("AI strength...")
    assert(has("Edit \"ai_levels\" in mod.json: it is not an object") and not has("Hard"), "locked")
end)

check("48d. decks: an opponent's face, chosen, changed, taken out", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {id = "mod", name = "Old", duelists = setmetatable({
                   {id = "a", copy = "Simon Muran", name = "Dark Simon"}, {replace = "Teana", name = "Tea"}}, {__list = true})}}})
        local function tab(name) while not has(name) do press("More") end press(name) end
        local function drops(path)
            local n = 0
            for _, each in ipairs(dropped) do if each.path == path then n = n + 1 end end
            return n
        end
        local function answer(path)
            event({type = "picture", card = "x", path = path})
            show()
        end
        local function row(name)
            for _ = 1, 40 do
                if has(name) then return press(name) end
                event({type = "wheel", x = 100, y = 400, wheel = -1})
                show()
            end
            error(touch .. ": no " .. name)
        end
        press("Old")
        tab("Decks")
        press("Simon Muran")
        press("Face...")
        assert(has("The disc's own") and button_of("Take out").color == dofile(folder .. "widgets.lua").colors.disabled, touch .. ": none")
        press("Choose...")
        assert(chosen[#chosen].card == "face-1", touch .. ": asked for by its number")
        answer("images/a.png")
        assert(pictures[#pictures].source == "images/a.png" and pictures[#pictures].small == "face", touch .. ": drawn as a face")
        press("Choose...")
        answer("images/b.png")
        press("Done")
        assert(has("Face... *"), touch .. ": marked")
        row("Tea")
        press("Face...")
        press("Choose...")
        row("Dark Simon") -- another opponent by the time the answer comes
        answer("images/joey.png")
        press("Face...")
        assert(has("Its base's"), touch .. ": not on the one now chosen")
        press("Choose...")
        assert(chosen[#chosen].card == "face-mod-a", touch .. ": an own one by its name")
        answer("images/dark.png")
        press("Save")
        local edits = saved[1].duelists
        local face, whole, made = {}, 0, nil
        for _, each in ipairs(edits) do
            if each.entry then made = each.entry else face[each.place] = each.face whole = whole + (each.keep_name and 0 or 1) end
        end
        assert(#edits == 3 and whole == 0 and face[1] == "images/dark.png" and face[2] == "images/joey.png", touch .. ": the file's two")
        assert(made.replace == "Simon Muran" and made.portrait == "images/b.png" and made.name == nil, touch .. ": and one that is only a face")
        assert(drops("images/a.png") == 1 and drops("images/b.png") + drops("images/joey.png") + drops("images/dark.png") == 0, touch .. ": files")
        press("Take out")
        press("Done")
        for _ = 1, 40 do event({type = "wheel", x = 100, y = 400, wheel = 1}) end
        show()
        press("Simon Muran")
        press("Face... *")
        press("Take out")
        assert(has("The disc's own"), touch .. ": the disc's again")
        press("Save")
        edits = saved[2].duelists
        assert(#edits == 2 and edits[1].place == 1 and edits[1].face == false and edits[1].keep_name, touch .. ": taken out of its entry")
        assert(edits[2].place == 3 and edits[2].present == false, touch .. ": the entry that was only a face goes")
        assert(drops("images/b.png") == 1 and drops("images/dark.png") == 1 and drops("images/joey.png") == 0, touch .. ": and their files")
        assert(not project_unsaved(), touch .. ": all saved")
    end
    ui.touch = 0
end)

check("49. the tower: a floor with its opponent, deck and reward", function()
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        start()
        create_mod("My Mod 2!")
        local function tab(name) while not has(name) do press("More") end press(name) end
        -- A line below the window: the wheel brings it in sight.
        local function reach(name)
            for _ = 1, 20 do
                if has(name) then return press(name) end
                event({type = "wheel", x = 700, y = 500, wheel = -1})
                show()
            end
            error(touch .. ": not to be reached: " .. name)
        end
        tab("Tower")
        press("New")
        type("S")
        type("i")
        local times = 0
        for _, t in ipairs(texts) do if t.text == "001  Simon Muran" then times = times + 1 end end
        assert(times == 1, touch .. ": an opponent once in the list")
        press("001  Simon Muran")
        reach("The opponent's life points")
        type("4000")
        key("enter")
        press("Done")
        reach("Its deck")
        assert(has("The opponent's own"), touch .. ": its own before a card is added")
        press("Add a card")
        type("Kuriboh")
        press("007  Kuriboh")
        type("3")
        key("enter")
        assert(has_part("3 of 40 cards"), touch .. ": three copies")
        press("Add a card")
        type("Card 1")
        press("001  Card 1")
        assert(after("Copies") == "1", touch .. ": another card's copies, not the last one's")
        press("Take out")
        press("Add a card")
        key("escape")
        key("escape")
        assert(has("Copies") and has("Add a card"), touch .. ": Escape goes back to the deck")
        key("escape")
        assert(has("Opponent") and not has("Copies"), touch .. ": and from the deck to the lines")
        reach("Starchips, first win")
        type("25")
        key("enter")
        press("Done")
        assert(has("Starchips, first win"), touch .. ": Done goes back to the line pressed")
        reach("Cards, first win")
        press("Add a card")
        type("Kuriboh")
        press("007  Kuriboh")
        assert(has("007  Kuriboh"), touch .. ": the reward's card")
        press("Done")
        press("The tower")
        press("Name")
        type("My Tower")
        key("enter")
        press("Done")
        reach("Cards a won duel gives")
        press("As the player set")
        press("Done")
        assert(has("As the player set"), touch .. ": the drops")
        press("1  Simon Muran")
        press("Copy")
        press("1  Simon Muran")
        reach("Its deck")
        press("2  Simon Muran")
        assert(has("Opponent") and not has("Copies"), touch .. ": another floor shuts the deck")
        local light = button_of("2  Simon Muran")
        assert(light and light.y > button_of("The tower").y and light.h < 60, touch .. ": the light is on the floor shown")
        press("Up")
        press("Remove")
        press("Save")
        local tower = saved[1].members.tower
        assert(tower.name == "My Tower" and tower.floors[1].duelist == "Simon Muran", touch .. ": saved, named")
        assert(tower.floors[1].life_points.opponent == 4000 and tower.floors[1].deck.Kuriboh == 3,
               touch .. ": its life points and deck")
        assert(tower.floors[1].reward.starchips == 25 and tower.floors[1].reward.cards[1] == "Kuriboh",
               touch .. ": its reward")
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", tower = {floors = setmetatable({5, {}, {duelist = "1"}}, {__list = true})}}}})
        press("Old")
        tab("Tower")
        press("1  None")
        assert(has_part("It is no floor"), touch .. ": a floor that is a number")
        assert(has("3  Simon Muran"), touch .. ": an opponent written by its number")
        press("2  None")
        press("Opponent")
        press("Cancel")
        start({mods = {{name = "Old", folder = "old"}},
               manifests = {old = {name = "Old", limits = {life_points = {start = 12000, opponent = 9000}},
                                   tower = {floors = setmetatable({{duelist = 1}}, {__list = true})}}}})
        press("Old")
        tab("Tower")
        press("1  Simon Muran")
        assert(has("12000  (the game's)") and has("9000  (the game's)"), touch .. ": the life points the Values tab gives")
        press("The player's life points")
        assert(has_part("empty for 12000"), touch .. ": said under the field too")
        start({mods = {{name = "Old", folder = "old"}}, manifests = {old = {name = "Old", tower = 7}}})
        press("Old")
        tab("Tower")
        assert(has_part("It is no tower"), touch .. ": a tower that is a number")
        press("Name")
        press("Done")
    end
    ui.touch = 0
end)

check("50a. a row whose two texts do not fit: its own name stays whole, the long value is cut", function()
    local Map = dofile(folder .. "map_rules.lua")
    local blob = {}
    for n = 1, Map.COUNT do
        local p = {gate = 0, pitch = 0, heading = 0, distance = 0, target_x = 0, target_z = 0, marker_x = 0, marker_y = 0,
                   confirm = 0, pad = 0, exits = {}}
        for i = 1, Map.EXITS do
            p.exits[i] = {condition = Map.condition_value("set", 71), x = 0, y = 0, buttons = 0x8000, arrow = 0, destination = 12,
                          steps = 1, pad = 0}
        end
        blob[n] = Map.pack(p)
    end
    cards.map = function() return {before = table.concat(blob), after = table.concat(blob)} end
    start()
    create_mod("My Mod 2!")
    while not has("Map") do press("More") end
    press("Map")
    texts = {}
    draw(640, 720)
    assert(has("Arrow 1") and has("Arrow 4"), "the arrows' names are whole")
    local value = after("Arrow 1")
    assert(value:match("^Left, to Duel Ground") and #value < #"Left, to Duel Ground / Old Duel Ground, after flag 71", "the value is cut: " .. value)
    for _, t in ipairs(texts) do assert(t.x + ui.text_width(t.text) <= 640, "past the right edge: " .. t.text) end
end)

check("50. the campaign map: an arrow, Confirm, the camera, and back to the disc", function()
    local Map = dofile(folder .. "map_rules.lua")
    local NAMES = {"Metropolis", "Forest Shrine", "Desert Shrine", "King's Valley", "Sea Shrine",
                   "Shrine of Glory", "Mountain Shrine", "Forbidden Ruins", "Meadow Shrine", "Vast Shrine",
                   "Town Plaza", "Shrine", "Duel Ground / Old Duel Ground", "Card Shop / Old Card Shop",
                   "Pharaoh's Palace", "Hiding Card Shop"}
    local function place(n)
        local p = {gate = 0, pitch = 100, heading = n, distance = 1000, target_x = n, target_z = -n,
                   marker_x = n, marker_y = n, confirm = 0, pad = 0, exits = {}}
        for i = 1, Map.EXITS do
            p.exits[i] = {condition = 0, x = 10 * i, y = 20 * i, buttons = 0x1000 * i, arrow = i - 1,
                          destination = (n + i) % 16, steps = 10, pad = 0}
        end
        if n == 0 then -- Arrow 2: none on the disc
            p.exits[2] = {condition = 0, x = 0, y = 0, buttons = 0, arrow = 0,
                          destination = Map.NO_EXIT, steps = 0, pad = 0}
        end
        return p
    end
    local blob = {}
    for n = 1, Map.COUNT do blob[n] = Map.pack(place(n - 1)) end
    local disc = {before = table.concat(blob), after = table.concat(blob)}
    for _, touch in ipairs({0, 44}) do
        ui.touch = touch
        cards.map = function() return disc end
        start()
        create_mod("My Mod 2!")
        local function tab(name) while not has(name) do press("More") end press(name) end
        tab("Map")
        -- A line below the window: the wheel brings it in sight, down or up.
        local function wheel(x, dir) event({type = "wheel", x = x, y = 500, wheel = dir}); show() end
        -- A row of the list opened over the lines, by the label it is under (the places' names are also on the left).
        local function pick_under(label, name)
            local from
            for i, t in ipairs(texts) do if t.text == label then from = i break end end
            assert(from, touch .. ": no line " .. label)
            for i = from + 1, #texts do
                if texts[i].text == name then
                    event({type = "down", x = texts[i].x, y = texts[i].middle, button = 1})
                    event({type = "up", x = texts[i].x, y = texts[i].middle, button = 1})
                    show()
                    return
                end
            end
            error(touch .. ": no " .. name .. " under " .. label)
        end
        local function see(name)
            for _ = 1, 20 do
                if has(name) then return end
                wheel(200, -1)
            end
        end
        for _, name in ipairs(NAMES) do see(name) assert(has(name), touch .. ": the place named " .. name) end
        for _ = 1, 20 do
            if has("Metropolis") then break end
            wheel(200, 1)
        end
        press("Metropolis")
        -- Arrow 1: led elsewhere by its list, its direction, and when it is taken.
        press("Arrow 1")
        assert(has("Leads to") and after("Leads to") == "Forest Shrine", touch .. ": the arrow's lines, where it leads")
        press("Leads to")
        pick_under("Nowhere: no arrow", "Sea Shrine")
        assert(after("Leads to") == "Sea Shrine", touch .. ": led elsewhere by the list")
        press("Taken with")
        assert(after("Taken with") == "Right", touch .. ": its direction, turned to Right")
        press("When")
        assert(has("After a flag") and has("Story flag"), touch .. ": When turned to a flag")
        key("escape")
        assert(has("Confirm") and not has("Leads to"), touch .. ": Escape from the arrow to the lines")
        -- An arrow that was none, led somewhere: the disc's defaults for it.
        press("Arrow 2")
        assert(has("Nowhere: no arrow"), touch .. ": an arrow that is none")
        press("Leads to")
        pick_under("Nowhere: no arrow", "Desert Shrine")
        assert(after("Taken with") == "Right" and after("Frames of the move") == "16",
               touch .. ": a new arrow: Right, 16 frames")
        key("escape")
        -- Confirm: no "Metropolis" (0 enters the place), and it sets a place's number.
        press("Confirm")
        local at
        for i, t in ipairs(texts) do if t.text == "Enters this place" then at = i break end end
        assert(at and texts[at + 1].text == "Forest Shrine", touch .. ": Confirm's list has no Metropolis")
        pick_under("Enters this place", "Town Plaza")
        assert(after("Confirm") == "Goes to Town Plaza", touch .. ": Confirm's place set")
        -- A camera number, typed with a minus.
        press("Heading")
        type("-12")
        key("enter")
        assert(after("Done") == "-12", touch .. ": a camera number with a minus")
        press("Done")
        assert(has("changed"), touch .. ": \"changed\" beside the place")
        press("Save")
        local data = saved[1].members.data
        local file = setmetatable({data = setmetatable(data, {__list = true})}, {__order = {"data"}})
        function file:member(name) return self[name] end
        local back = Map.read(file, disc)
        assert(back[1].confirm == 10 and back[1].heading == -12, touch .. ": saved, read back by Map.read")
        assert(back[1].exits[1].destination == 4 and back[1].exits[2].steps == 16, touch .. ": its arrows too")
        press("As on the disc")
        assert(not has("changed"), touch .. ": \"As on the disc\" puts the place back")
        -- Escape: from the list to the arrow, from the arrow to the lines; a place shuts what is open.
        press("Arrow 1")
        press("Leads to")
        key("escape")
        assert(has("Taken with"), touch .. ": Escape from the list to the arrow")
        key("escape")
        assert(has("Confirm") and not has("Taken with"), touch .. ": Escape from the arrow to the lines")
        press("Arrow 1")
        press("Forest Shrine")
        assert(has("Confirm") and not has("Leads to"), touch .. ": another place shuts what is open")
        -- The story flag typed: the flag's line opens the number field.
        press("Arrow 1")
        assert(after("When") == "Always" and not has("Story flag"), touch .. ": no flag to type while it is always open")
        press("When")
        press("When")
        assert(after("When") == "Before a flag", touch .. ": Always, after a flag, before it")
        press("Story flag")
        type("84")
        key("enter")
        assert(after("Done") == "84", touch .. ": the story flag typed")
        press("Done")
        key("escape")
        assert(after("Arrow 1") == "Up, to Desert Shrine, before flag 84", touch .. ": the arrow in a few words")
        -- No map on the disc to read: the tab says so.
        cards.map = nil
        start()
        create_mod("No Map")
        tab("Map")
        assert(has("The disc's map cannot be read"), touch .. ": no yfm.cards.map, said")
    end
    ui.touch = 0
end)

-- --- what the screens cost ----------------------------------------------------
--
-- The game stops a script past CALL_BUDGET Lua instructions in one call, or past MEMORY_LIMIT of memory (64 MB;
-- editor_window.c), and the work not saved is lost. Here the disc has its real size (722 cards, 25,146 fusions, about as many equips), and every draw and
-- press of every tab is counted (`counted`, lua_script_test.c): the most any may take is three million, under a
-- sixth of that (the dearest today: the first letter of a search over the fusions, which names every row once).
local function cost_test()
    local MOST, RITUAL = 3000000, 22
    local EQUIP = dofile(folder .. "names.lua").equip_type
    local count, fusions, equips, rituals, types = cards.count, disc_fusions, disc_equips, disc_rituals, card_types
    local seed, seen = 1, {}
    local function rnd(n) seed = seed * 48271 % 0x7FFFFFFF return seed % n + 1 end
    cards.count, disc_fusions, disc_equips, disc_rituals, card_types = 722, {}, {}, {}, {}
    for id = 301, 336 do card_types[id] = EQUIP end
    for id = 665, 692 do card_types[id] = RITUAL end
    while #disc_fusions < 25146 do
        local a, b = rnd(722), rnd(722)
        if a > b then a, b = b, a end
        if not seen[a * 1000 + b] then
            seen[a * 1000 + b] = true
            disc_fusions[#disc_fusions + 1] = {a, b, rnd(722)}
        end
    end
    for id = 301, 336 do
        for monster = 1, 600 do if rnd(4) == 1 then disc_equips[#disc_equips + 1] = {id, monster} end end
    end
    for id = 665, 692 do disc_rituals[#disc_rituals + 1] = {id, rnd(600), rnd(600), rnd(600), rnd(600)} end
    local list, at, worst = {}, nil, {}
    for i = 1, 40 do list[i] = {replace = i * 7, attack = 100 + i} end
    for i = 1, 20 do list[#list + 1] = {copy = i * 11, id = "own" .. i, name = "Own card " .. i} end
    list[#list + 1] = {copy = 301, id = "sword", name = "Sword"}
    list[#list + 1] = {copy = 665, id = "rit", name = "Rit"}
    mods = {{name = "Old", folder = "old"}}
    manifests = {old = {id = "mod", name = "Old", cards = list,
                        fusions = {{with = {5, "mod:own1:1"}, result = "mod:own2:1"}, {with = {1, 2}, result = 3}},
                        equips = {{card = "mod:sword:1", add = {1, 2}, remove = {}}}}}
    local function take(what, f, ...)
        local cost = counted(f, ...)
        if cost > (worst[at] and worst[at].cost or -1) then worst[at] = {cost = cost, what = what} end
    end
    local function look(what)
        texts, fills, pictures = {}, {}, {}
        take(what .. ", drawn", draw, 1600, 720)
    end
    local function send(what, e) take(what, event, e) look(what) end
    local function click(t, what)
        send(what, {type = "down", x = t.x, y = t.middle, button = 1})
        send(what, {type = "up", x = t.x, y = t.middle, button = 1})
    end
    local function hit(text) click(assert(has(text), at .. ": no text to press: " .. text), "press " .. text) end
    local function letters(text) for c in text:gmatch(".") do send("type " .. c, {type = "text", text = c}) end end
    -- The n-th card row in sight, of those right of x.
    local function row(n, x)
        local k = 0
        for _, t in ipairs(texts) do
            if t.x >= (x or 0) and (t.text:match("^%d%d%d  ") or t.text:match("^%+  ")) then
                k = k + 1
                if k == n then return click(t, "press row " .. n) end
            end
        end
        error(at .. ": no row " .. n)
    end
    local function open(name)
        at = name
        while not has(name) do hit("More") end
        hit(name)
    end
    at = "the mod opened"
    take("main.lua", dofile, folder .. "main.lua")
    look("the list of mods")
    hit("Old")
    for _, name in ipairs({"Cards", "Drops", "Decks", "Duelists", "Starter", "Packs", "Tower", "Map", "Stars", "Values"}) do open(name) end
    open("Cards") row(3) hit("Search a name or number") letters("card 7")
    open("Fusions") row(1) row(3) hit("Card name or number") letters("card 7")
    at = "a fusion added"
    for i, title in ipairs({"First card", "Second card", "Result card"}) do hit(title) row(i + 1) end
    hit("Add fusion")
    open("Equips") row(1) row(4)
    at = "a monster added to an equip"
    hit("Add a monster") row(5)
    open("Rituals") row(1) row(3)
    at = "Save"
    hit("Save")
    assert(#saved > 0, "the mod is saved")
    cards.count, disc_fusions, disc_equips, disc_rituals, card_types = count, fusions, equips, rituals, types
    collectgarbage()
    local memory = collectgarbage("count") / 1024
    print(string.format("editor cost: %.1f MB of memory kept", memory))
    local over = {}
    if memory > 32 then over[1] = string.format("%.1f MB kept", memory) end
    for name, each in pairs(worst) do
        print(string.format("editor cost: %-28s %5.2f million (%s)", name, each.cost / 1e6, each.what))
        if each.cost > MOST then over[#over + 1] = name .. ": " .. each.cost .. " (" .. each.what .. ")" end
    end
    table.sort(over)
    assert(#over == 0, "a screen costs more than " .. MOST .. " instructions: " .. table.concat(over, "; "))
end
if counted then check("57. every screen is far below the game's limit for a script, on a disc of the real size", cost_test) end

check("59a. edit_now opens the newest mod that is on and has cards, on the card on screen", function()
    start({
        edit_now = true,
        on_screen = 7,
        mods = {
            {id = "off-new", name = "Off New", folder = "off-new", on = false, changed = 400, cards = true},
            {id = "on-old", name = "On Old", folder = "on-old", on = true, changed = 100, cards = true},
            {id = "on-new", name = "On New", folder = "on-new", on = true, changed = 300, cards = true},
            {id = "pack", name = "Pack", folder = "pack", on = true, changed = 500, cards = false},
        },
        manifests = {
            ["off-new"] = {name = "Off New"},
            ["on-old"] = {name = "On Old"},
            ["on-new"] = {name = "On New"},
            ["pack"] = {name = "Pack"},
        },
    })
    assert(has("On New"), "the newer mod that is on and has cards opens")
    assert(has("Kuriboh is on the screen."), "the bar names the card on screen")
    assert(after("Name") == "Kuriboh", "card 7 is chosen")
end)

check("59b. edit_now with no mod that is on and has cards shows the list of mods", function()
    start({
        edit_now = true,
        on_screen = 7,
        mods = {
            {id = "off", name = "Off", folder = "off", on = false, changed = 200, cards = true},
            {id = "pack", name = "Pack", folder = "pack", on = true, changed = 300, cards = false},
        },
        manifests = {off = {name = "Off"}, pack = {name = "Pack"}},
    })
    assert(has("Editor"), "the list of mods shows")
    assert(has("Off") and has("Pack"), "the mods are listed")
    assert(not has("Kuriboh is on the screen."), "no mod opened")
end)

check("59c. edit_now with on_screen_own opens that mod on its added card, even if another mod is newer", function()
    for _, place in ipairs({1, 2}) do -- the entry makes two cards, one row for both
    start({
        edit_now = true,
        on_screen = 7,
        on_screen_own = "owner:ding:" .. place,
        mods = {
            {id = "owner", name = "Owner", folder = "owner", on = true, changed = 100, cards = true},
            {id = "newer", name = "Newer", folder = "newer", on = true, changed = 500, cards = true},
        },
        manifests = {
            owner = {name = "Owner", cards = {{copy = 7, id = "ding", name = "Ding", count = 2}}},
            newer = {name = "Newer"},
        },
    })
    assert(has("Owner"), "the owning mod opens")
    assert(has("Ding is on the screen."), "the bar names the added card")
    assert(has('It makes more than one card ("count")'), "the added card is chosen: its row says what it is")
    end
    start({edit_now = true, on_screen = 7, mods = {{id = "bad", name = "Bad", folder = "bad", on = true, changed = 1, cards = true}},
           manifests = {}})
    assert(has("Editor") and has("cannot read bad"), "a mod that cannot be read: the list, and why")
end)

check("59d. edit_now with an own card of a mod not in the list shows the list of mods", function()
    start({
        edit_now = true,
        on_screen = 7,
        on_screen_own = "missing:ding:1",
        mods = {
            {id = "other", name = "Other", folder = "other", on = true, changed = 100, cards = true},
        },
        manifests = {other = {name = "Other"}},
    })
    assert(has("Editor"), "the list of mods shows")
    assert(has("Other"), "the listed mod is shown")
    assert(not has("Ding is on the screen."), "no mod opened")
end)

check("59e. without edit_now, the list shows and opening the owner by hand starts on on_screen_own", function()
    start({
        on_screen = 7,
        on_screen_own = "owner:ding:1",
        mods = {
            {id = "owner", name = "Owner", folder = "owner", on = true, changed = 100, cards = true},
        },
        manifests = {
            owner = {name = "Owner", cards = {{copy = 7, id = "ding", name = "Ding"}}},
        },
    })
    assert(has("Editor") and has("Owner"), "the list of mods shows first")
    press("Owner")
    assert(has("Ding is on the screen."), "opening the owner starts on its added card")
    assert(after("Name") == "Ding", "the added card is chosen")
end)

check("59f. edit_now with no card on screen shows the list of mods", function()
    start({
        edit_now = true,
        mods = {
            {id = "on-new", name = "On New", folder = "on-new", on = true, changed = 100, cards = true},
        },
        manifests = {["on-new"] = {name = "On New"}},
    })
    assert(has("Editor") and has("On New"), "the list of mods shows")
end)

check("59i. edit_now with no card but a duelist opens Decks on that opponent", function()
    local mods_on = {{id = "on-new", name = "On New", folder = "on-new", on = true, changed = 100, cards = true}}
    local manifests_on = {["on-new"] = {name = "On New"}}
    -- A mod that changes no duelist: the Decks tab lists every opponent of the disc and starts on the one the game
    -- shows, saying so once. The Drops tab is on the same opponent.
    start({edit_now = true, on_screen_duelist = 2, mods = mods_on, manifests = manifests_on})
    assert(has("Teana is on the screen."), "the bar names the duelist on screen")
    assert(has("208  10.2%"), "the Decks tab is on opponent 2's deck")
    press("Drops")
    assert(has("007  Kuriboh"), "the Drops tab is on the same opponent")
    -- A mod that replaces it: the Duelists tab chooses its row.
    start({edit_now = true, on_screen_duelist = 2, mods = mods_on,
           manifests = {["on-new"] = {name = "On New",
                                      duelists = {{id = "a", replace = "Teana", name = "Dark Teana"}}}}})
    press("Duelists")
    assert(has("Identity: a"), "the duelist's row is chosen")
    -- A card on screen wins over the duelist beside it.
    start({edit_now = true, on_screen = 7, on_screen_duelist = 2, mods = mods_on, manifests = manifests_on})
    assert(has("Kuriboh is on the screen."), "the bar names the card")
    assert(not has("208  10.2%"), "and the Cards screen opens, not the Decks one")
    -- A duelist a mod adds opens the mod that adds it, on that duelist; one without an id of its own opens none.
    local two = {{id = "on-new", name = "On New", folder = "on-new", on = true, changed = 100, cards = true},
                 {id = "foes", name = "Foes", folder = "foes", on = true, changed = 1}}
    local with_foes = {["on-new"] = {name = "On New"},
                       foes = {id = "foes", name = "Foes", duelists = {{id = "rival", copy = "Teana", name = "Rival"}}}}
    start({edit_now = true, on_screen_duelist = 60, on_screen_duelist_own = "foes:rival", mods = two, manifests = with_foes})
    assert(has("Rival is on the screen."), "the bar names the added duelist")
    assert(has("208  10.2%"), "its deck starts as Teana's")
    press("Drops")
    assert(has("007  Kuriboh"), "the Drops tab is on it too")
    -- The file lost it since the game read it: the mod's duelists, and nobody else's deck.
    start({edit_now = true, on_screen_duelist = 60, on_screen_duelist_own = "foes:gone", mods = two, manifests = with_foes})
    assert(has("Add a duelist...") and not has("128  6.2%"), "a duelist the file has no more opens no other's deck")
    start({edit_now = true, on_screen_duelist = 60, mods = two, manifests = with_foes})
    assert(has("Editor") and has("On New") and has("Foes"), "no id: the list of mods shows")
    -- Only the first mod opened starts on it, also when its Decks tab was never shown.
    start({on_screen_duelist = 2, mods = two, manifests = with_foes})
    press("On New")
    press("Back")
    press("Foes")
    press("Decks")
    assert(has("128  6.2%") and not has_part("is on the screen."), "the second mod starts on opponent 1")
end)

check("59j. edit_now with on_screen_ui opens Values on Duel screen", function()
    local mods_on = {{id = "on-mod", name = "On Mod", folder = "on-mod", on = true, changed = 20, cards = true}}
    local manifests_on = {["on-mod"] = {id = "on-mod", name = "On Mod"}}
    start({edit_now = true, on_screen_ui = "field", mods = mods_on, manifests = manifests_on})
    assert(has("Duel screen") and has_part("The field's name: ") and has("The FIELD box on the screen."),
           "on_screen_ui field opens Values on Duel screen with FIELD chosen")
    start({edit_now = true, on_screen_ui = "lp_player", mods = mods_on, manifests = manifests_on})
    assert(has("Duel screen") and has_part("Your LP: ") and has("The LP on the screen."),
           "on_screen_ui lp_player opens Values on Duel screen with Player LP chosen")
    start({edit_now = true, on_screen_ui = "field", mods = {}, manifests = {}})
    assert(has("Editor") and not has("Duel screen"), "no mod that fits: the list shows")
end)

check("59k. edit_now with on_screen_pack opens Packs on the pack on screen", function()
    local mods_on = {{id = "pack-mod", name = "Pack Mod", folder = "pack-mod", on = true, changed = 20, cards = true}}
    local manifests_on = {["pack-mod"] = {
        id = "pack-mod",
        name = "Pack Mod",
        packs = setmetatable({{id = "first", name = "First Pack", price = 100},
                              {id = "second", name = "Second Pack", price = 250}}, {__list = true}),
    }}
    start({edit_now = true, on_screen_pack = "pack-mod:second", mods = mods_on, manifests = manifests_on})
    assert(has("Second Pack") and has("250") and has("Second Pack is on the screen."),
           "on_screen_pack opens Packs with the second pack chosen")
    start({edit_now = true, on_screen_pack = "other-mod:second", mods = mods_on, manifests = manifests_on})
    assert(has("Editor") and not has("Second Pack"), "unlisted mod: the list shows")
end)

check("59t. edit_now with on_screen_tower opens the Tower on the floor on screen", function()
    local mods_on = {{id = "tower-mod", name = "Tower Mod", folder = "tower-mod", on = true, changed = 20, cards = true}}
    local manifests_on = {["tower-mod"] = {id = "tower-mod", name = "Tower Mod", tower = {name = "Spire",
        floors = setmetatable({{duelist = "Teana"}, {duelist = "Simon Muran", field = "Sea"}}, {__list = true})}}}
    start({edit_now = true, on_screen_tower = "tower-mod:2", mods = mods_on, manifests = manifests_on})
    assert(has("Floor 2 is on the screen.") and has("Sea (Umi)") and not has("Spire"), "the second floor's fields")
    start({edit_now = true, on_screen_tower = "tower-mod:9", mods = mods_on, manifests = manifests_on})
    assert(has("Spire") and not has_part("is on the screen."), "a floor the file has no more: the tower itself")
    start({edit_now = true, on_screen_tower = "other-mod:2", mods = mods_on, manifests = manifests_on})
    assert(has("Editor") and has("Tower Mod") and not has("Spire"), "unlisted mod: the list shows")
end)

check("59l. edit_now with on_screen_place opens Map on the place on screen", function()
    local mods_on = {{id = "map-mod", name = "Map Mod", folder = "map-mod", on = true, changed = 20, cards = true}}
    local manifests_on = {["map-mod"] = {id = "map-mod", name = "Map Mod"}}
    start({edit_now = true, on_screen_place = 4, mods = mods_on, manifests = manifests_on}) -- the game's place 3
    assert(has("King's Valley is on the screen."), "Map opens on the place, and the bar names it")
    start({edit_now = true, on_screen = 7, on_screen_place = 4, mods = mods_on, manifests = manifests_on})
    assert(has("Kuriboh is on the screen."), "a card on the screen comes first")
    start({edit_now = true, on_screen_place = 4, mods = {}, manifests = {}})
    assert(has("Editor") and not has_part("is on the screen."), "no mod that fits: the list shows")
end)

check("59h. leaving a card opened by Edit this card goes back to the game, past the list of mods", function()
    local one = {list = function()
        return {{id = "on-one", name = "On One", folder = "on-one", on = true, changed = 1, cards = true}}
    end, read = function() return {name = "On One"} end, on_screen = 7, edit_now = true}
    start(one)
    assert(has("Close") and not has("Back"), "the button says it closes the editor")
    press("Close")
    assert(closed, "the editor is closed")
    one.edit_now = nil
    start(one)
    press("On One")
    press("Back")
    assert(not closed and has("Editor"), "opened by hand, Back shows the list")
end)

check("59g. save reports whether the running game shows the card or another mod sets it", function()
    start({
        apply = function() return true end,
        game = function() return {attack = 1500, defense = 500} end,
    })
    create_mod("Save Check")
    press("007  Kuriboh")
    press("1000")
    type("1500")
    press("Save")
    assert(has("Saved. The game shows it now."), "matching numbers say the game shows it now")

    press("1500")
    type("1600")
    cards.game = function() return {attack = 3500, defense = 2500} end
    press("Save")
    assert(has("Saved, but another mod sets it: 3500 / 2500."),
           "different numbers report what the game shows")
    press("1600")
    type("1650")
    cards.game = function() return {attack = 3500, defense = 500} end
    press("Save")
    assert(has("Saved, but another mod sets it: 3500 / 500."), "ATK alone is enough")

    -- The name the mod gives it: another mod's in the running game, then its own. One it does not give (a
    -- translation's, say) is not compared.
    press("1650")
    type("1660")
    cards.game = function() return {name = "Curiboh", attack = 1660, defense = 500} end
    press("Save")
    assert(has("Saved. The game shows it now."), "a name the mod does not give is not compared")
    press("Kuriboh")
    type("My ")
    press("Save")
    assert(has("Saved, but the game says Curiboh."), "another name in the game is told")
    press("My Kuriboh")
    type("Oh ")
    cards.game = function() return {name = "Oh My Kuriboh", attack = 1660, defense = 500} end
    press("Save")
    assert(has("Saved. The game shows it now."), "the mod's name in the game")
    press("1660")
    type("1700")
    cards.game = nil
    press("Save")
    assert(has("Saved. The game shows it now."), "absent game function still says the game shows it now")

    press("1700")
    type("1800")
    cards.game = function() error("game unavailable") end
    press("Save")
    assert(has("Saved. The game shows it now."), "raising game function still says the game shows it now")
end)

for _, c in ipairs(checks) do
    local ok, why = pcall(c.f)
    if not ok then error(c.name .. ": " .. tostring(why), 0) end
end
print("editor screens: ok")
