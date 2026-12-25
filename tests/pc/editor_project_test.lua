-- Tests editor/project.lua without the game:
-- ./tmp/luatest.exe tests/pc/editor_project_test.lua editor/project.lua editor/names.lua editor/pools.lua
local paths = {...}
local project_path, names_path, pools_path, fusion_path, equip_path, random_path, ritual_random_path,
      duelist_random_path = ...
local Project, Names = dofile(project_path), dofile(names_path)
local Pools = pools_path and dofile(pools_path)

local CARDS = {
    {name = "Blue-eyes White Dragon", attack = 3000, defense = 2500, level = 8, type = 0, attribute = 0,
     star1 = 8, star2 = 1},
    {name = "Kuriboh", attack = 300, defense = 200, level = 1, type = 7, attribute = 1, star1 = 1, star2 = 1},
    {name = "Kuwagata α", attack = 1000, defense = 800, level = 4, type = 9, attribute = 2, star1 = 4, star2 = 0},
    {name = "Dark Hole", attack = 0, defense = 0, level = 0, type = 20, attribute = 0, star1 = 0, star2 = 0},
    {name = "Tiny", attack = 0, defense = 0, level = 1, type = 1, attribute = 3, star1 = 2, star2 = 0},
}
local disc_calls = 0
local game = {count = #CARDS, disc = function(id)
    disc_calls = disc_calls + 1
    local card = {}
    for key, value in pairs(CARDS[id] or {}) do card[key] = value end
    return card
end}

local function project(manifest) return Project.new(game, Names, "mods/x", "x", manifest) end
local function size(t)
    local n = 0
    for _ in pairs(t) do n = n + 1 end
    return n
end
local function same(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return a == b end
    for key, value in pairs(a) do if not same(value, b[key]) then return false end end
    for key in pairs(b) do if a[key] == nil then return false end end
    return true
end

local function test1()
    local p, calls = project(), disc_calls
    assert(not p:is_changed(1) and not p:unsaved(), "a new project has nothing changed or unsaved")
    assert(p:card(1).name == "Blue-eyes White Dragon", "a card has the disc's name")
    assert(p:card(1).attack == 3000 and disc_calls == calls + 1, "a card has the disc's values, read once")
    assert(p:card(1) == p:card(1) and disc_calls == calls + 1, "a card is read from the disc once")
    assert(size(p:fields(1)) == 0, "a new project has no fields")
end

local function test2()
    local p = project()
    p:set(1, "attack", 100)
    assert(p:is_changed(1) and p:unsaved(), "a set field is a change and unsaved")
    local fields = p:fields(1)
    assert(size(fields) == 1 and fields.attack == 100, "only the set field is written")
    assert(p:disc(1).attack == 3000, "the disc's card is not altered")
    p:set(1, "attack", 3000)
    assert(not p:is_changed(1) and size(p:fields(1)) == 0, "the disc's value is no change and no field")
    assert(not p:unsaved(), "and nothing is left to save")
    p:set(1, "attack", 2000)
    p:save(function() return true end)
    p:set(1, "attack", 3000)
    assert(p:unsaved() and next(p:fields(1)) == nil, "once saved, taking it back is a change of the file")
end

local function test3()
    local p = project()
    p:set(1, "attack", 100)
    p:set(1, "name", "Other")
    p:set(2, "level", 5)
    p:reset(1)
    assert(not p:is_changed(1) and p:card(1).name == "Blue-eyes White Dragon", "a reset card is the disc's")
    assert(size(p:fields(1)) == 0 and p:is_changed(2), "a reset card has no fields, another stays changed")
end

local function test4()
    local p = project()
    p:set(2, "type", 0)
    assert(p:fields(2).type == "Dragon", "a type comes out by name")
    p:set(1, "attribute", 1)
    assert(p:fields(1).attribute == "Dark", "an attribute comes out by name")
    p:set(3, "star1", 8)
    p:set(3, "star2", 1)
    assert(same(p:fields(3).stars, {"Sun", "Mars"}), "stars come out by name")
    p:set(5, "star1", 8)
    assert(p:fields(5).stars[2] == 0, "a star of none is the number 0")
    p:set(5, "type", 24)
    assert(p:fields(5).type == 24, "a type past 23 is its number")
end

local function test5()
    local p = project({name = "x", cards = {
        {replace = 1, attack = 500},
        {replace = "2", level = 3},
        {replace = "blue eyes white dragon", defense = 99},
        {replace = "KUWAGATA α", level = 9},
        {replace = 4, type = "Warrior", attribute = 2},
        {copy = 1, attack = 1},
        {replace = 99, attack = 1},
        {replace = 1, description = "kept"},
    }})
    assert(p:card(1).attack == 500, "a replace by number reads its entry")
    assert(p:card(2).level == 3, "a replace by a number in a string reads its entry")
    assert(p:card(1).defense == 99, "a replace by name in other case and punctuation reads its entry")
    assert(p:card(3).level == 9, "a replace by a name that is not ASCII reads its entry")
    assert(p:card(4).type == 3 and p:card(4).attribute == 2, "a type and an attribute read by name or number")
    assert(p:card(1).attack ~= 1, "an entry with copy is ignored")
    assert(p:card(1).description == "kept" and p:fields(1).description == "kept", "a description is kept")
    assert(not project({name = "x"}):unsaved(), "a manifest without cards reads nothing")
    assert(size(project({cards = 5}):fields(1)) == 0, "a manifest whose cards is not a table reads nothing")
end

local function test6()
    local p = project({cards = {{replace = 1, defense = 99}, {replace = 1, attack = 700}}})
    assert(p:card(1).attack == 700, "the later entry's value wins")
    assert(p:card(1).defense == 99, "the earlier entry's other values stay")
    -- A later entry's name and text take the earlier one's place whether it gives them or not (cards.c add_entry).
    local q = project({cards = {{replace = 1, name = "Mine", description = "My text"}, {replace = 1, attack = 700}}})
    assert(q:card(1).name == "Blue-eyes White Dragon", "a later entry without a name gives the disc's name back")
    assert(q:card(1).description == nil, "a later entry without a description gives the disc's text back")
    local r = project({cards = {{replace = 1}, {replace = 1, name = "Mine", description = "My text"}}})
    assert(r:card(1).name == "Mine" and r:card(1).description == "My text", "the later entry's name and text win")
    local e = project({cards = {{replace = 1, name = "Mine"}, {replace = 1, name = "", description = ""}}})
    assert(e:card(1).name == "Blue-eyes White Dragon", "an empty name is none: the disc's")
    assert(e:card(1).description == nil, "an empty description is none: the disc's")
    local n = project({cards = {{replace = 1, name = "Mine"}, {replace = 1, notes = "n"}}})
    assert(n:card(1).name == "Mine", "an entry of notes alone keeps the earlier entry's name")
    local b = project({cards = {{replace = 1, name = "Mine", art = "a.png"}, {replace = 1, notes = "n"}}})
    assert(b:card(1).name == "Mine" and b:art(1).big == "a.png", "name and picture stay together under an entry of notes")
    b = project({cards = {{replace = 1, name = "Mine", art = "a.png"}, {replace = 1, attack = 700}}})
    assert(b:card(1).name == "Blue-eyes White Dragon" and b:art(1).big == nil, "and go together under any other")
    local s = project({cards = {{replace = 1, defense = 99, level = 5}, {replace = 1, attack = 700}}})
    assert(s:card(1).defense == 99 and s:card(1).level == 5, "stats stay as the earlier entry set them")
end

local function test7()
    local p = project()
    p:set(4, "type", 3)
    local fields = p:fields(4)
    assert(fields.type == "Warrior", "a magic card can be made a monster")
    assert(fields.stars ~= nil, "a magic card made a monster writes stars, unchanged")
end

local function test8()
    local writes = {}
    local function write(folder, name, cards) writes[#writes + 1] = {folder, name, cards} return true end
    local p = project()
    p:set(1, "attack", 100)
    p:set(1, "name", "Other")
    assert(p:save(write) == true, "a save that writes succeeds")
    assert(writes[1][1] == "mods/x" and writes[1][2] == "x", "a new project writes its folder and name")
    assert(size(writes[1][3]) == 1, "only the touched cards are written")
    local card = writes[1][3][1]
    assert(card.attack == 100 and card.name == "Other", "a written card has its whole fields")
    assert(not p:unsaved(), "after a save nothing is unsaved")
    p:set(2, "level", 5)
    p:save(write)
    assert(writes[2][2] == nil, "a saved project writes no name")
    assert(writes[2][3][2] ~= nil and writes[2][3][1] == nil, "only cards touched since the last save")
    p:set(3, "attack", 1)
    local ok, why = p:save(function() return nil, "no room" end)
    assert(ok == nil and why == "no room", "a write that fails returns its why")
    assert(p:unsaved(), "a failed save leaves the project unsaved")
end

local function test9()
    local p = project({cards = {{replace = 1, attack = 500}}})
    local written = "none"
    p:save(function(_, _, cards) written = cards return true end)
    assert(type(written) == "table" and size(written) == 0, "a manifest read and saved untouched writes no card")
end

-- A copy takes its base as of its place in the file (cards.c add_entry: the entries in order, each copy
-- made from the card as it is then), while a replace after it changes the base alone. As
-- tests/pc/cards_order_test.c has it: a copy of card 1, then a replace of 1. The fields the game copies
-- are project.lua's COPIED_FROM_BASE: name and description are not among them (cards.c Cards_NameCodes
-- keeps the name of the disc card a base is).
local function test10()
    local function with_added(manifest)
        local had = Project.Added
        Project.Added = dofile((project_path:gsub("project%.lua$", "")) .. "added_cards.lua")
        local p = project(manifest)
        Project.Added = had
        return p
    end
    local before = with_added({cards = {
        {copy = 1, id = "twin"},
        {replace = 1, attack = 2200, type = "Warrior", defense = 100, level = 3, attribute = 2, stars = {"Mars", "Sun"}},
    }})
    local item = before:added_cards()[1]
    assert(item.snapshot ~= nil and item.snapshot.attack == 3000 and item.snapshot.type == 0,
           "a copy before a replace keeps the base as it was")
    assert(item.snapshot.defense == 2500 and item.snapshot.level == 8 and item.snapshot.attribute == 0 and
           item.snapshot.star1 == 8 and item.snapshot.star2 == 1,
           "every copied field, not the replace's: defense, level, attribute, stars")
    local shown = before:added_card(item)
    assert(shown.attack == 3000 and shown.type == 0 and shown.defense == 2500 and shown.level == 8 and
           shown.attribute == 0 and shown.star1 == 8 and shown.star2 == 1,
           "and its card is that: the disc's values, not the replace's")
    assert(before:card(1).attack == 2200 and before:type_of(1) == 3, "the base itself has the replace's values")
    assert(before:type_of(item.id) == 0, "the copy's type is the base's as of its place")

    -- The effect: a replace that changes it does not reach a copy before it.
    local effect = with_added({cards = {
        {copy = 2, id = "shooter"},
        {replace = 2, effect = 4},
    }})
    assert(effect:added_card(effect:added_cards()[1]).effect == 2 and effect:effect_of(effect:added_cards()[1].id) == 2,
           "a copy before a replace of its base's effect plays as the base did")

    -- A copy after the replace takes the replaced values: as before.
    local after = with_added({cards = {
        {replace = 1, attack = 2200, type = "Warrior"},
        {copy = 1, id = "twin"},
    }})
    local later = after:added_cards()[1]
    assert(later.snapshot == nil, "no replace later: no snapshot")
    assert(after:added_card(later).attack == 2200 and after:added_card(later).type == 3,
           "a copy after a replace takes its values")
    assert(after:type_of(later.id) == 3, "and its type")

    -- A variant is made in the game's second pass, after every replace: it takes the final values.
    local variant = with_added({cards = {
        {copy = 1, id = "shade", variant_permille = 500},
        {replace = 1, attack = 2200},
    }})
    local shade = variant:added_cards()[1]
    assert(shade.snapshot == nil and variant:added_card(shade).attack == 2200,
           "a variant takes the values every replace leaves")

    -- Between two replaces of its base, the copy sees the first one's values (it is made after it, before
    -- the second), and a replace after it does not reach it.
    local between = with_added({cards = {
        {replace = 1, attack = 1000},
        {copy = 1, id = "twin"},
        {replace = 1, attack = 2200},
    }})
    local middle = between:added_cards()[1]
    assert(middle.snapshot ~= nil and middle.snapshot.attack == 1000 and between:added_card(middle).attack == 1000,
           "a copy between two replaces sees the first one's values")

    -- Two copies of one base, one on each side of a replace: each sees its own place.
    local two = with_added({cards = {
        {copy = 1, id = "early"},
        {replace = 1, attack = 2200},
        {copy = 1, id = "late"},
    }})
    assert(two:added_card(two:added_cards()[1]).attack == 3000 and two:added_card(two:added_cards()[2]).attack == 2200,
           "two copies of one base, each as of its place")

    -- A field the copy gives itself is its own, over the snapshot.
    local giving = with_added({cards = {
        {copy = 1, id = "twin", attack = 1},
        {replace = 1, attack = 2200},
    }})
    local giver = giving:added_cards()[1]
    assert(giver.snapshot ~= nil and giver.snapshot.attack == 3000 and giving:added_card(giver).attack == 1,
           "the copy's own attack is over its snapshot")

    -- A locked copy (it makes two cards) is made by the game at its place too: it has the snapshot.
    local locked = with_added({cards = {
        {copy = 1, id = "many", count = 2},
        {replace = 1, attack = 2200},
    }})
    local lots = locked:added_cards()[1]
    assert(lots.locked and lots.snapshot ~= nil and lots.snapshot.attack == 3000, "a locked copy keeps its base as of its place")

    -- Save takes the snapshots from the list the writer wrote (yfm.project.save hands it back as the
    -- second value of `write`), never from a guess: the walk of Project.new on that list is the rule.
    -- A writer that returns only true (an old one, a stub) leaves the snapshots as they are.
    local reset = with_added({cards = {
        {replace = 1, attack = 1000},
        {copy = 1, id = "twin"},
        {replace = 1, attack = 2200},
    }})
    local twin = reset:added_cards()[1]
    assert(twin.snapshot ~= nil and reset:added_card(twin).attack == 1000, "before any change: the file's values")
    reset:set(5, "attack", 1) -- another card: the base is untouched, and its entries keep their order
    assert(not reset:is_touched(1) and reset:added_card(twin).attack == 1000, "another card touched: the snapshot stays")
    reset:set(1, "attack", 500)
    -- Between an edit and its Save the copy keeps the last snapshot: the file's, not a predicted one.
    assert(reset:is_touched(1) and reset:added_card(twin).attack == 1000,
           "the base touched, before the Save: the last snapshot stays")
    -- The writer's list, as ModProject_Merge makes it: the touched base folded into one entry after the copy.
    local before_attack, before_notes = reset:card(1).attack, reset:notes(1)
    reset:save(function() return true, {cards = {{copy = 1, id = "twin"}, {replace = 1, attack = 500}}} end)
    assert(reset:added_card(twin).attack == 3000 and reset:added_card(twin).type == 0,
           "after the Save: the copy shows its base as of its place in the written list, with no replace before it")
    -- The walk is made on a throwaway project: the live one is not touched but for the items' snapshot and at.
    assert(reset:card(1).attack == before_attack and reset:notes(1) == before_notes,
           "the Save leaves the live base card as it was: " .. tostring(reset:card(1).attack) .. " " .. tostring(reset:notes(1)))
    -- A writer that says nothing of the list leaves that snapshot: no prediction of its own.
    reset:set(1, "attack", 700)
    reset:save(function() return true end)
    assert(reset:added_card(twin).attack == 3000, "a Save that hands back no list keeps the snapshot")
    -- The property of every written list: the session shows what a fresh Project.new of that same list
    -- shows -- its copy's card and type -- and the live base is not touched by it.
    local function saved_as_reopened(list, what)
        local base_attack, base_notes = reset:card(1).attack, reset:notes(1)
        reset:save(function() return true, {cards = list} end)
        local reopened = with_added({cards = list})
        local mine, theirs = reset:added_card(twin), reopened:added_card(reopened:added_cards()[1])
        assert(mine.attack == theirs.attack and mine.type == theirs.type,
               what .. ": the session is what a fresh load of the written list is: " ..
               tostring(mine.attack) .. "/" .. tostring(mine.type) .. " ~ " .. tostring(theirs.attack) .. "/" .. tostring(theirs.type))
        assert(reset:card(1).attack == base_attack and reset:notes(1) == base_notes,
               what .. ": the live base card is left as it was")
        return mine
    end
    -- The written list with a replace before the copy, as the writer makes it (the session's 900): the copy takes it.
    reset:set(1, "attack", 900)
    local taken = saved_as_reopened({{replace = 1, attack = 900}, {copy = 1, id = "twin"}},
                                    "a replace before the copy in what was written")
    assert(taken.attack == 900, "and it reaches the copy: " .. tostring(taken.attack))
    -- The notes-only shape, as the writer makes it (a replace of the base with fields before the copy, a
    -- notes-only entry of it after): the property again, and the notes-only entry after gives nothing.
    local noted = {{replace = 1, attack = 700}, {copy = 1, id = "twin"}, {replace = 1, notes = "n"}}
    reset:set(1, "attack", 700)
    local noted_card = saved_as_reopened(noted, "a notes-only entry after the copy")
    assert(noted_card.attack == 700, "the replace before it is what the copy took: " .. tostring(noted_card.attack))
    -- And a copy before every replace of its base in what was written: the disc's values.
    reset:set(1, "attack", 900)
    local disc_card = saved_as_reopened({{copy = 1, id = "twin"}, {replace = 1, attack = 900}},
                                        "a copy before every replace of the written list")
    assert(disc_card.attack == 3000, "is the disc's: " .. tostring(disc_card.attack))

    -- The trap threshold too (a field the game copies, COPIED_FROM_BASE): a copy of a trap card takes the
    -- threshold the entries before it gave, not one a replace after it gives. It is no field of the card:
    -- read_entry keeps it in trap_points, which trap_of reads (as the screen does).
    local trap = with_added({cards = {
        {replace = 4, trap_threshold = 900},
        {copy = 4, id = "stopper"},
        {replace = 4, trap_threshold = 1500},
    }})
    local stopper = trap:added_cards()[1]
    assert(stopper.snapshot ~= nil and stopper.snapshot.trap_threshold == 900 and trap:added_card(stopper).trap_threshold == 900,
           "a copy between two replaces of its base keeps its trap threshold as of its place")
    assert(trap:trap_of(4) == 1500 and trap:fields(4).trap_threshold == 1500, "the base itself has the last replace's threshold")
end

local function art_tests()
    local function art_of(entries, id)
        local manifest = entries and {cards = entries} or nil
        return project(manifest):art(id or 1)
    end
    local none = art_of(nil)
    assert(type(none) == "table" and next(none) == nil, "a card of no entry has no pictures")
    assert(next(art_of({{replace = 1, attack = 5}})) == nil, "an entry without pictures has none either")

    local both = art_of({{replace = 1, art = "a.png"}})
    assert(both.big == "a.png" and both.small == "a.png", "\"art\" is the big picture and the small one")
    assert(both.big_see_through == false and both.small_see_through == false, "which are not see-through by default")

    local over = art_of({{replace = 1, art = "a.png", thumbnail = "t.png"}})
    assert(over.big == "a.png" and over.small == "t.png", "\"thumbnail\" is the small one, over \"art\" of the same entry")
    local alone = art_of({{replace = 1, thumbnail = "t.png"}})
    assert(alone.big == nil and alone.small == "t.png", "a thumbnail alone is the small picture only")

    local clear = art_of({{replace = 1, art = "a.png", art_transparent = true}})
    assert(clear.big_see_through == true and clear.small_see_through == true, "\"art_transparent\": true counts for both")
    assert(art_of({{replace = 1, art = "a.png", art_transparent = 1}}).big_see_through == true, "a number but 0 is true (Json_Bool)")
    assert(art_of({{replace = 1, art = "a.png", art_transparent = 0.5}}).big_see_through == true, "a fraction too")
    assert(art_of({{replace = 1, art = "a.png", art_transparent = 0}}).big_see_through == false, "0 is not")
    assert(art_of({{replace = 1, art = "a.png", art_transparent = "yes"}}).big_see_through == false, "nor is a text")

    -- cards.c: art_handles[id] = parts ? art_handle : ... : 0, for each entry that is not of notes alone.
    local later = art_of({{replace = 1, art = "a.png", art_transparent = true}, {replace = 1, thumbnail = "t.png"}})
    assert(later.big == nil and later.small == "t.png", "a later entry's pictures are all the card has: the big one is the disc's")
    assert(later.small_see_through == false, "and not see-through by the earlier one's word")
    assert(next(art_of({{replace = 1, art = "a.png"}, {replace = 1, attack = 5}})) == nil, "a later entry of none takes it away")
    local noted = art_of({{replace = 1, art = "a.png"}, {replace = 1, notes = "mine"}})
    assert(noted.big == "a.png" and noted.small == "a.png", "one of notes alone does not")
    local back = art_of({{replace = 1, thumbnail = "t.png"}, {replace = 1, art = "a.png"}})
    assert(back.big == "a.png" and back.small == "a.png", "and its \"art\" is the small one too")

    assert(next(art_of({{replace = 1, art = ""}})) == nil, "an empty \"art\" is no picture")
    assert(next(art_of({{replace = 1, art = 5}})) == nil, "a number is no picture")
    assert(art_of({{replace = 1, art = "a.png", thumbnail = ""}}).small == "a.png", "an empty thumbnail leaves \"art\"")
    local odd = art_of({{replace = 1, art = "./art/../a b.png"}})
    assert(odd.big == "./art/../a b.png", "a path is kept as written")

    local p = project({cards = {{replace = 1, art = "a.png", thumbnail = "t.png", art_transparent = true}}})
    assert(p:is_changed(1), "a picture is a change of the card")
    assert(same(p:fields(1), {art = "a.png", thumbnail = "t.png", art_transparent = true}),
           "and a field: Save writes art, thumbnail and art_transparent")
    local written = "none"
    p:save(function(_, _, cards) written = cards return true end)
    assert(type(written) == "table" and size(written) == 0, "a mod opened and not touched saves no card")

    p = project()
    p:set_art(1, "art", "a.png")
    assert(p:art(1).big == "a.png" and p:art(1).small == "a.png", "set_art: art is the big picture and the small")
    assert(p:unsaved(), "set_art marks the card for Save")
    p:set_art(1, "thumbnail", "t.png")
    assert(p:art(1).big == "a.png" and p:art(1).small == "t.png", "set_art: a thumbnail is the small one")
    p:set_art(1, "art", nil)
    assert(p:art(1).big == nil and p:art(1).small == "t.png", "set_art: nil takes a part out")
    p:set_art(1, "art", "b.png")
    assert(p:art(1).big == "b.png" and p:art(1).small == "t.png", "set_art: setting art keeps a thumbnail")
    p:set_art(1, "thumbnail", "")
    assert(p:art(1).small == "b.png", "set_art: an empty text is none, and art is the small one again")
    p:set_art(1, "frame", "c.png")
    assert(p:art(1).big == "b.png", "set_art knows art and thumbnail only")
    p:set_art(1, "art", 5)
    assert(next(p:art(1)) == nil, "set_art: a number is no path, and with neither left there is no picture")

    p = project()
    p:set_art_transparent(1, true)
    assert(next(p:art(1)) == nil and not p:unsaved(), "set_art_transparent does nothing without a picture")
    p:set_art(1, "art", "a.png")
    p:set_art_transparent(1, true)
    assert(p:art(1).big_see_through == true and p:fields(1).art_transparent == true, "set_art_transparent: true")
    p:set_art_transparent(1, false)
    assert(p:art(1).big_see_through == false and p:fields(1).art_transparent == nil,
           "set_art_transparent: false is no field (the C writer writes false as null)")
    p:set_art_transparent(1, true)
    p:set_art(1, "art", nil)
    assert(next(p:art(1)) == nil, "with neither picture left there is no picture")
    assert(p:fields(1).art_transparent == nil, "and the see-through flag goes too")

    p = project({cards = {{replace = 1, art = "a.png"}}})
    p:set(1, "attack", 10)
    local out = p:fields(1)
    assert(out.art == "a.png" and out.attack == 10,
           "a card whose ATK alone is changed keeps its picture in what Save writes")

    p = project({cards = {{replace = 1, art = "a.png", art_transparent = true}}})
    assert(p:is_changed(1), "a card with a picture of its own is changed")
    p:reset(1)
    assert(next(p:art(1)) == nil and not p:is_changed(1), "reset takes the pictures out too")
    assert(p:unsaved(), "and that is unsaved")

    -- A random round trip: the pictures read, an ATK set, Save's fields read again, the pictures the same.
    math.randomseed(20240601)
    local function pick(list) return list[math.random(#list)] end
    local function maybe(entry, key, values)
        if math.random(#values + 1) > 1 then entry[key] = pick(values) end
    end
    for n = 1, 400 do
        local entries = {}
        for i = 1, math.random(1, 3) do
            local entry = {replace = 1}
            maybe(entry, "art", {"a.png", "", 5})
            maybe(entry, "thumbnail", {"t.png", "", 7})
            maybe(entry, "art_transparent", {true, false, 0, 1, 0.5, "yes"})
            if math.random(2) == 1 then entry.attack = math.random(0, 5000) end
            if math.random(2) == 1 then entry.notes = "n" .. i end
            entries[#entries + 1] = entry
        end
        local q = project({cards = entries})
        local seen = q:art(1)
        q:set(1, "attack", q:card(1).attack + 1)
        local saved
        q:save(function(_, _, cards) saved = cards return true end)
        local again_entry = saved[1]
        again_entry.replace = 1
        local again = project({cards = {again_entry}}):art(1)
        assert(seen.big == again.big and seen.small == again.small and
               seen.big_see_through == again.big_see_through and seen.small_see_through == again.small_see_through,
               "the pictures come back the same: case " .. n)
    end
end

-- A card's frame and tags, as cards.c reads them, and what a Save keeps of them when another field is changed.
do
    local function card(entry)
        entry.replace = 1
        local p = project({cards = {entry}})
        return p:card(1), p
    end
    for value, frame in pairs({Purple = 5, gold = 1, Monster = 1, BLUE = 4, Type = 7, ["3"] = 4, [0] = 1, [6] = 7, [7] = 0, [-1] = 0,
                               [false] = 0, Rainbow = "Rainbow"}) do
        local got = card({frame = value}).frame
        assert(got == frame, "frame " .. tostring(value) .. ": " .. tostring(got))
    end
    assert(card({}).frame == 0 and card({}).tags == false, "left out")
    for _, entry in ipairs({{frame = "Orange", tags = {"god", "", 5, "hero"}}, {frame = "Type", tags = {}}, {frame = "Rainbow"}, {tags = "god"}}) do
        local now, p = card(entry)
        assert(not p:unsaved() and p:is_changed(1), "read, and the mod's")
        p:set(1, "attack", 10)
        local out = p:fields(1)
        assert(out.frame == entry.frame, "the frame stays: " .. tostring(out.frame))
        assert(same(out.tags, entry.tags and (entry.tags[1] == "god" and {"god", "hero"} or {}) or nil), "and the tags")
        assert(now.attack == 10, "beside the change")
    end
    local p = project()
    p:set(1, "tags", "  god ,, a hero,god")
    assert(same(p:card(1).tags, {"god", "a hero"}) and Project.tags_text(p:card(1).tags) == "god, a hero", "words, each once")
    p:set(1, "tags", "[ ]")
    assert(same(p:fields(1).tags, {}) and Project.tags_text(p:card(1).tags) == "[]", "cleared")
    p:set(1, "tags", " , ")
    assert(p:card(1).tags == false and not p:unsaved() and not p:is_changed(1), "no words: left out again")
    p:set(1, "tags", string.rep("\u{e9}", 20))
    assert(p:card(1).tags[1] == string.rep("\u{e9}", 15), "31 bytes at most, no letter cut in two")
end

-- The card one plays as: what the file wrote stays while it says the same, one the disc lacks too.
do
    for _, text in ipairs({"dark hole", "4", 4, "Nobody's", 0, 999}) do
        local p = project({cards = {{replace = 2, effect = text}}})
        p:set(2, "attack", 10)
        assert(p:fields(2).effect == text, "kept as written: " .. tostring(p:fields(2).effect))
        p = project({cards = {{replace = 2, effect = text}}})
        assert(p:is_changed(2) and not p:unsaved(), "the mod's: " .. tostring(text))
        p:reset(2)
        assert(next(p:fields(2)) == nil and p:unsaved(), "and taken away: " .. tostring(text))
    end
    for _, odd in ipairs({false, true, {4}, "", 4.5}) do
        local none = project({cards = {{replace = 2, effect = odd}}})
        none:set(2, "attack", 10)
        assert(none:fields(2).effect == nil, "what names nothing is none: " .. tostring(odd))
    end
    local twice = project({cards = {{replace = 2, effect = 4}, {replace = 2, effect = "Nobody's"}}})
    twice:set(2, "attack", 10)
    assert(twice:effect_of(2) == 4 and twice:fields(2).effect == 4, "of two entries, the one that names a card")
    local p = project({cards = {{replace = 2, effect = "Dark Hole"}}})
    p:set(2, "effect", 4)
    assert(not p:unsaved() and p:fields(2).effect == "Dark Hole", "the one it has is no change")
    p:set(2, "effect", 5)
    assert(p:unsaved() and p:effect_of(2) == 5 and p:fields(2).effect == 5, "another")
    p:set(2, "effect", 2)
    assert(p:effect_of(2) == 2 and p:fields(2).effect == nil and not p:is_changed(2) and p:unsaved(), "its own: left out")
    assert(#p:effects_for(1) == 0, "a monster plays as none")
    assert(same(p:effects_for(4), {4}), "a magic card as the disc's magic cards")
    p:set(1, "type", 20)
    assert(same(p:effects_for(1), {4}), "by the type the mod gives it")
    p:set(1, "type", 23)
    assert(#p:effects_for(1) == 0, "an equip has its own rules")
end

-- A trap's highest ATK and the modder's notes.
do
    local names = setmetatable({attack_traps = {[4] = 500}, trap_type = 20}, {__index = Names})
    local null = function() return setmetatable({replace = 4, trap_threshold = false}, {__null = {trap_threshold = true}, __order = {"replace", "trap_threshold"}}) end
    local function trap(...) return Project.new(game, names, "mods/x", "x", {cards = {...}}) end
    local p = trap()
    assert(p:is_attack_trap(4) and p:trap_default(4) == 500 and p:trap_of(4) == nil, "the disc's")
    assert(not p:is_attack_trap(1) and p:trap_default(1) == nil, "a monster has none")
    for key, value in pairs({["Dark Hole"] = 800, ["4"] = 800}) do
        local all = Project.new(game, names, "mods/x", "x", {trap_thresholds = {[key] = value}})
        assert(all:trap_default(4) == 800 and all:trap_of(4) == nil, "the mod's for every one: " .. key)
    end
    assert(Project.new(game, names, "mods/x", "x", {trap_thresholds = {["4"] = 65536}}):trap_default(4) == 500, "past the most")
    for _, points in ipairs({0, 1800, 65535, 65536, -1, "800"}) do
        local q = trap({replace = 4, trap_threshold = points})
        local good = math.type(points) == "integer" and points >= 0 and points < 65536
        assert(q:trap_of(4) == (good and points or nil), "read: " .. tostring(points))
        assert(q:is_changed(4) and not q:unsaved(), "the mod's change of the card: " .. tostring(points))
        q:set(4, "name", "Other")
        assert(q:fields(4).trap_threshold == points and q:is_changed(4), "kept as it was: " .. tostring(points))
    end
    local nulled = trap({replace = 4, trap_threshold = 900}, null())
    assert(nulled:trap_of(4) == nil and nulled:fields(4).trap_threshold == false, "a null is kept, and is none")
    assert(trap({replace = 4, trap_threshold = 900}, {replace = 4, trap_threshold = "x"}):trap_of(4) == 900, "a refused one takes none away")
    p:set(4, "trap_threshold", 99999)
    assert(p:trap_of(4) == 65535 and p:unsaved(), "held at the most")
    p:set(4, "trap_threshold", nil)
    assert(p:trap_of(4) == nil and not p:unsaved() and not p:is_changed(4), "left out again")
    local n = trap({replace = 2, notes = "one"}, {replace = 2, notes = "two\nthree"}, {replace = 4, trap_threshold = 5, notes = "x"})
    assert(n:notes(2) == "one\ntwo\nthree" and not n:is_changed(2) and not n:unsaved(), "all of them, and no change of the card")
    n:set(2, "attack", 10)
    assert(n:fields(2).notes == "one\ntwo\nthree", "kept beside a change")
    n:reset(4)
    assert(n:notes(4) == "x" and n:trap_of(4) == nil and n:fields(4).notes == "x" and n:unsaved(), "as on the disc, but for the notes")
    n:set(4, "notes", " \n")
    assert(n:notes(4) == "" and next(n:fields(4)) == nil, "emptied, they are none")
end

-- The game's numbers: what a member of mod.json makes of each, and what a change makes of the member.
do
    local Numbers = dofile((project_path:gsub("project%.lua$", "numbers.lua")))
    local function field(group, label)
        for i, each in ipairs(Numbers.GROUPS) do
            if each.title == group then
                for _, f in ipairs(Numbers.fields(Project.new(game, Names, "x", "x", nil, {count = 1, names = {"Simon Muran"}}), i)) do
                    if f.label == label then return f end
                end
            end
        end
        error("no number " .. label)
    end
    local function ordered(order, t) return setmetatable(t, {__order = order, __null = {}}) end
    local function reads(manifest, f, value, own, what)
        local got, said = Numbers.get(project(manifest), f)
        assert(got == value and said == own, what .. ": " .. tostring(got) .. " " .. tostring(said))
    end
    local start, yours, its, cap = field("Duel", "Starting LP"), field("Duel", "Your starting LP"), field("Duel", "The computer's LP"), field("Duel", "LP cap")
    reads({}, start, 8000, false, "the game's")
    reads({}, cap, nil, false, "none of its own")
    reads({limits = {life_points = 12000}}, start, 12000, true, "a number is the start")
    reads({limits = {life_points = 12000}}, yours, 12000, false, "and what each side has")
    reads({limits = {life_points = {start = 12000, player = 5}}}, yours, 5, true, "its own")
    reads({limits = {life_points = 70000}}, start, 65535, true, "held at the most")
    for _, odd in ipairs({0, -1, "8000", true, {}}) do reads({limits = {life_points = {start = odd}}}, start, 8000, false, "left out") end
    reads({limits = {card_drops = 100}}, field("Rewards", "Cards a win deals"), nil, false, "past the most, where none is held")
    reads({limits = {stats = 100, attack = 7}}, field("Duel", "ATK cap"), 7, true, "ATK's own")
    reads({limits = {stats = 100, attack = 7}}, field("Duel", "DEF cap"), 100, false, "DEF by both's")
    reads({chest_overflow = {limit = 4}}, field("Deck and chest", "Copies in the chest"), 4, false, "the chest's other name")
    local chest, worth = field("Deck and chest", "Copies in the chest"), field("Deck and chest", "Starchips past them")
    for _, odd in ipairs({{limit = 4, starchips = -1}, {limit = 300, starchips = 5}, {limit = "4", starchips = 5}}) do
        reads({chest_overflow = odd}, chest, 250, false, "taken whole or not at all")
        reads({chest_overflow = odd}, worth, 0, false, "nor what it is worth")
    end
    reads({chest_overflow = {starchips = 5}}, worth, 5, true, "either may be left out")
    do
        local duelists = setmetatable({all = 100, x = 1}, {__order = {"all", "x", "all", "x"}, __null = {}, __again = {[3] = 200, [4] = 2}})
        local t = project({limits = {life_points = {duelists = duelists}}})
        Numbers.set(t, field("LP by duelist", "Every duelist: its LP"), 300)
        local meta = getmetatable(t:member("limits").life_points.duelists)
        assert(t:member("limits").life_points.duelists.all == 300 and meta.__again[3] == nil and meta.__again[4] == 2, "its later value goes, another's stays")
    end
    for _, wrong in ipairs({5, "x", {1, 2}}) do reads({limits = wrong}, start, 8000, false, "no object") end
    reads({limits = {life_points = {duelists = {["A l l"] = 7}}}}, field("LP by duelist", "Every duelist: its LP"), 7, true, "every duelist's")
    reads({limits = {life_points = {duelists = {ALL = {player = 8}}}}}, field("LP by duelist", "Every duelist: your LP"), 8, true, "on your side")
    reads({equip_bonus_default = -700}, field("Cards", "Every equip adds"), -700, true, "a number by itself")
    -- Put in and taken out: the member as a person would write it, what is not known kept in its place.
    local p = project({limits = ordered({"mine", "life_points"}, {mine = {1}, life_points = 12000})})
    local file = p:member("limits")
    Numbers.set(p, yours, 5)
    assert(same(p:member("limits"), {mine = {1}, life_points = {start = 12000, player = 5}}), "the number made an object")
    assert(file.life_points == 12000 and p:unsaved(), "the file's own not written over")
    Numbers.set(p, cap, 99999999)
    assert(p:member("limits").life_points.max == 65535, "held at the most")
    Numbers.set(p, cap, nil)
    Numbers.set(p, yours, nil)
    assert(not p:unsaved() and same(p:member("limits"), {mine = {1}, life_points = 12000}), "the number again, and nothing to save")
    Numbers.set(p, field("Rank", "Score at the start"), 60)
    assert(table.concat(getmetatable(p:member("limits")).__order, " ") == "mine life_points rank_score", "a new one at the end")
    Numbers.set(p, field("Rank", "Score at the start"), nil)
    Numbers.set(p, start, nil)
    assert(same(p:member("limits"), {mine = {1}}), "a section with nothing left goes")
    local q = project()
    Numbers.set(q, start, 4000)
    assert(same(q:member("limits"), {life_points = 4000}), "a new one")
    local written
    assert(q:save(function(...) written = select(11, ...) return true end) and same(written, {limits = {life_points = 4000}}), "handed to the Save")
    assert(not q:unsaved() and Numbers.get(q, its) == 4000, "and the file's then")
    Numbers.set(q, start, nil)
    assert(q:member("limits") == nil and q:save(function(...) written = select(11, ...) return true end) and written.limits == false, "taken out")
    assert(q:save(function(...) written = select(11, ...) return true end) and written == nil, "nothing to hand")
    -- What an equip adds goes by it at once.
    Numbers.set(q, field("Cards", "Every equip adds"), 900)
    q:set(1, "type", "Equip")
    assert(q:equip_bonus(1) == 900, "an equip with none of its own")
end

-- What a new game begins with: the written decks and the pools.
do
    local Starters = dofile((project_path:gsub("project%.lua$", "starters.lua")))
    local function ordered(order, t) return setmetatable(t, {__order = order, __null = {}}) end
    local deck = ordered({"name", "weight", "Kuriboh", "mod:x", "2", "nobody", "Tiny"},
                         {name = "One", weight = 3, Kuriboh = 10, ["mod:x"] = 5, ["2"] = 1, nobody = 9, Tiny = 24})
    local p = project({starter = deck})
    local cards, total = Starters.cards(p, "deck", deck)
    assert(#cards == 3 and cards[1].id == 2 and cards[1].count == 11, "one named twice is one card")
    assert(cards[2].id == nil and cards[2].name == "mod:x" and total == 40, "another mod's counts, and nobody does not")
    assert(Starters.problem(p, "deck", deck) == nil and Starters.warning(p, "deck", deck), "dealt, with a warning")
    assert(Starters.name("deck", deck, 1) == "One" and Starters.number("deck", deck) == 3, "its name and weight")
    Starters.set_card(p, "deck", 1, 2, 3)
    local now = p:member("starter")
    assert(now.Kuriboh == 3 and now["2"] == nil and now["mod:x"] == 5 and now.nobody == 9, "set once, the rest kept")
    assert(deck.Kuriboh == 10 and p:unsaved(), "the file's own not written over")
    assert(getmetatable(now).__order[3] == "Kuriboh" and not getmetatable(now).__list, "in its place, and a lone deck still")
    assert(Starters.problem(p, "deck", now):find("32 of 40"), "left out")
    Starters.set_card(p, "deck", 1, 2, 0)
    assert(p:member("starter").Kuriboh == nil, "taken out")
    for _, odd in ipairs({{weight = -1}, {weight = 40000}, {weight = "3"}, 5, setmetatable({}, {__list = true})}) do
        assert(Starters.problem(p, "deck", odd), "refused")
    end
    local second = Starters.add(p, "deck", 1)
    assert(second == 2 and getmetatable(p:member("starter")).__list and p:member("starter")[2].name == "One copy", "a copy makes a list")
    Starters.set(p, "deck", 2, "weight", 0)
    assert(p:member("starter")[2].weight == 0 and p:member("starter")[1].weight == 3, "of that one alone")
    Starters.remove(p, "deck", 1)
    assert(#p:member("starter") == 1 and p:member("starter")[1].name == "One copy", "the first removed")
    Starters.remove(p, "deck", 1)
    assert(p:member("starter") == nil, "none left")
    local q = project()
    assert(Starters.add(q, "pool") == 1 and q:member("starter_pools")[1].draws == 0, "an empty pool")
    Starters.set(q, "pool", 1, "draws", 16)
    assert(Starters.problem(q, "pool", q:member("starter_pools")[1]) and Starters.drawn(q) == 0, "which cannot draw")
    Starters.set_card(q, "pool", 1, 2, 100)
    local pool = q:member("starter_pools")[1]
    assert(pool.cards.Kuriboh == 100 and Starters.problem(q, "pool", pool) == nil and Starters.drawn(q) == 16, "with a card it does")
    assert(not q:member("starter") and #Starters.list(q, "deck") == 0, "no deck by it")
    for _, odd in ipairs({"x", 5, true}) do assert(#Starters.list(project({starter_pools = odd}), "pool") == 0, "no list") end
end

-- The Guardian Stars: the bonus of each pair as stars.c works it out, and what a change writes.
do
    local Stars = dofile((project_path:gsub("project%.lua$", "star_rules.lua")))
    local function list(...) return setmetatable({...}, {__list = true}) end
    local function gets(section, a, d, bonus, what)
        local got = Stars.bonus(project({guardian_stars = section}), a, d)
        assert(got == bonus, what .. ": " .. got)
    end
    local MARS, JUPITER, NEPTUNE, MERCURY, SUN, VENUS = 1, 2, 6, 7, 8, 10
    gets(nil, MARS, JUPITER, 500, "the next of its cycle")
    gets(nil, JUPITER, MARS, -500, "and back")
    gets(nil, NEPTUNE, MARS, 500, "round the first cycle")
    gets(nil, VENUS, MERCURY, 500, "round the second")
    gets(nil, MARS, 3, 0, "not two on")
    gets(nil, MARS, MERCURY, 0, "nor across")
    for other = 1, 15 do gets(nil, 11, other, 0, "a new one is neutral") gets(nil, other, 13, 0, "both ways") end
    gets({default_bonus = 300}, MARS, JUPITER, 300, "another default")
    gets({default_bonus = 40000}, MARS, JUPITER, 500, "one past the most")
    gets({replace = true}, MARS, JUPITER, 0, "no cycles")
    local fire = {id = 11, name = {fr = "Feu", ["en-us"] = "Fire"}, beats = list("Grass", SUN)}
    local stars = list(fire, {id = 12, name = "Grass"}, {id = 1, name = "Ares"})
    gets({stars = stars}, 11, 12, 500, "beats, by a name further down")
    gets({stars = stars}, 12, 11, -500, "and the opposite")
    gets({stars = stars, default_bonus = 700}, SUN, 11, -700, "by the default")
    gets({stars = stars, matchups = list({attacker = "feu", defender = "Ares", bonus = 1000, mirror = true})}, 11, 1, 1000, "by any name")
    gets({stars = stars, matchups = list({attacker = "feu", defender = "Mars", bonus = 1000, mirror = true})}, 1, 11, -1000, "the mirror")
    gets({stars = list({id = 11, name = "Mars"}), matchups = list({attacker = "Mars", defender = 3, bonus = 7})}, 1, 3, 7, "the disc's name first")
    gets({stars = list({id = 11, name = "Old"}, {id = 11, name = "New"}), matchups = list({attacker = "Old", defender = 3, bonus = 7})}, 11, 3, 0,
         "a later name takes the earlier one's place")
    gets({matchups = list({attacker = "1", defender = " 3", bonus = 7, mirror = 1})}, 3, 1, -7, "a number as text, and 1 for true")
    gets({matchups = list({attacker = 1, defender = 3}, {attacker = 1, defender = 3, bonus = "x"})}, 1, 3, 500, "no bonus is the default")
    gets({stars = list({id = 9, beats = list(2)}, {id = 2, beats = list(9)})}, 2, 9, 500, "of two that beat each other, the later in the list")
    gets({stars = list({id = 1, beats = list(1)})}, 1, 1, -500, "one that beats itself, as the game reads it")
    for _, odd in ipairs({"x", 5, list(1), {stars = 5, matchups = "x"}, {stars = list(1, {id = "x"})}}) do gets(odd, MARS, JUPITER, 500, "odd") end
    local p = project({guardian_stars = {stars = stars, mine = 1}})
    assert(Stars.name(p, 11) == "Fire" and Stars.name(p, 1) == "Ares" and Stars.name(p, 2) == "Jupiter", "names")
    local names = Stars.names(p)
    assert(#names == 12 and names[11] == "Fire" and names[0] == "None", "for the lists")
    Stars.set_bonus(p, 11, 1, 900)
    local section = p:member("guardian_stars")
    assert(#section.matchups == 1 and section.matchups[1].bonus == 900 and section.mine == 1, "a matchup of its own")
    Stars.set_bonus(p, 11, 1, 800)
    assert(#p:member("guardian_stars").matchups == 1 and Stars.bonus(p, 11, 1) == 800 and Stars.bonus(p, 1, 11) == 0, "changed, one way")
    Stars.set_bonus(p, 11, 1, 0)
    assert(p:member("guardian_stars").matchups == nil and not p:unsaved(), "what the rest gives needs none")
    local q = project({guardian_stars = {matchups = list({attacker = 1, defender = 3, bonus = 5, mirror = true, note = "n"})}})
    Stars.set_bonus(q, 1, 3, 9)
    assert(Stars.bonus(q, 1, 3) == 9 and Stars.bonus(q, 3, 1) == -5, "over a mirror, whose other side stays")
    Stars.set_name(p, 11, "Flame")
    assert(p:member("guardian_stars").stars[1].name.fr == "Feu" and Stars.name(p, 11) == "Flame" and fire.name["en-us"] == "Fire", "in its language")
    Stars.set_name(p, 1, "Mars")
    assert(#p:member("guardian_stars").stars == 2, "its own name back says nothing")
    Stars.set_bonus(p, 2, 12, 50)
    Stars.remove(p, 12)
    section = p:member("guardian_stars")
    assert(#section.stars == 1 and #section.stars[1].beats == 1 and section.stars[1].beats[1] == SUN and section.matchups == nil, "gone, and what named it")
    assert(Stars.add(p) == 12 and Stars.name(p, 12) == "Star 12", "the first number free")
    for _ = 1, 3 do Stars.add(p) end
    assert(Stars.add(p) == nil, "fifteen at most")
    local r = project()
    Stars.set_default(r, 300) Stars.set_cycles(r, false) Stars.set_choice(r, 3)
    assert(same(r:member("guardian_stars"), {default_bonus = 300, replace = true, choice = "best"}) and Stars.choice(r) == 3, "what goes for all")
    Stars.set_default(r, 500) Stars.set_cycles(r, true) Stars.set_choice(r, 1)
    assert(r:member("guardian_stars") == nil and not r:unsaved(), "and back")
end

-- The card packs: what each says, its pools by a list or by weights, and its identity through a new name.
do
    local Packs = dofile((project_path:gsub("project%.lua$", "pack_rules.lua")))
    local function list(...) return setmetatable({...}, {__list = true}) end
    local function ordered(order, t) return setmetatable(t, {__order = order, __null = {}}) end
    local function field(key) for _, f in ipairs(Packs.FIELDS) do if f.key == key then return f end end end
    local pack = ordered({"name", "cards", "unlock"}, {name = "Legend of B.E.W.D.", cards = list("Kuriboh", 3, "Kuriboh", "mod:x"), unlock = {wins = 3}})
    local p = project({packs = list(pack)})
    for name, id in pairs({["  A -- b!! "] = "a-b", ["???"] = "pack", ["É9"] = "9"}) do assert(Packs.id({name = name}) == id, "the id of " .. name) end
    assert(Packs.id(pack) == "legend-of-b-e-w-d" and Packs.problem(p, pack, 1) == nil, "its id by its name")
    local cards, total = Packs.cards(p, pack.cards)
    assert(#cards == 3 and cards[1].weight == 2 and cards[3].name == "mod:x" and total == 4, "a list, each time it names one")
    Packs.set(p, 1, "name", "Dragons")
    local now = p:member("packs")[1]
    assert(now.id == "legend-of-b-e-w-d" and now.name == "Dragons" and now.unlock.wins == 3 and pack.name ~= "Dragons", "its identity stays")
    Packs.set(p, 1, "name", "Dragons 2")
    assert(p:member("packs")[1].id == "legend-of-b-e-w-d", "for good")
    local same_slug = project({packs = list({name = "A b"})})
    Packs.set(same_slug, 1, "name", "A-B")
    assert(same_slug:member("packs")[1].id == nil, "a name of the same id needs none")
    local function pool() return Packs.tiers(p, p:member("packs")[1])[1] end
    Packs.set_card(p, 1, pool(), 5, 1)
    assert(not getmetatable(p:member("packs")[1].cards).__order and p:member("packs")[1].cards[5] == "Tiny", "a list still")
    Packs.set_card(p, 1, pool(), 5, 7)
    now = p:member("packs")[1].cards
    assert(now.Tiny == 7 and now.Kuriboh == 2 and now["3"] == 1 and now["mod:x"] == 1, "weights, each as it weighed")
    assert(table.concat(getmetatable(now).__order, " ") == "Kuriboh 3 mod:x Tiny", "in their order")
    Packs.set_card(p, 1, pool(), 2, 0)
    assert(p:member("packs")[1].cards.Kuriboh == nil, "taken out")
    local name = Packs.add_tier(p, 1)
    now = p:member("packs")[1]
    assert(name == "uncommon" and now.cards == nil and now.tiers.common.cards.Tiny == 7, "its pool is the first of its tiers")
    local tiers = Packs.tiers(p, now)
    assert(#tiers == 2 and tiers[1].name == "common" and tiers[2].odds == 1 and #Packs.cards(p, tiers[2].cards) == 0, "and a new one after it")
    Packs.set_tier(p, 1, tiers[2], "odds", 0)
    Packs.set_card(p, 1, tiers[2], 1, 1)
    assert(p:member("packs")[1].tiers.uncommon.odds == 0 and #p:member("packs")[1].tiers.uncommon.cards == 1, "its odds and a card")
    Packs.remove_tier(p, 1, tiers[1])
    assert(#Packs.tiers(p, p:member("packs")[1]) == 1, "one taken away")
    local guarded = project({packs = list({name = "G", tiers = {rare = {cards = list(1)}}, pity = {rare = 5}})})
    Packs.remove_tier(guarded, 1, Packs.tiers(guarded, guarded:member("packs")[1])[1])
    assert(not guarded:unsaved(), "not one the pack counts on")
    local value, own = Packs.get({cost = {starchips = 7}, price = 9}, field("price"))
    assert(value == 7 and own, "the cost is the price")
    local c = project({packs = list({name = "C", cost = {starchips = 7, cards = {["1"] = 1}}, cards = list(1)})})
    Packs.set(c, 1, "price", 20)
    assert(c:member("packs")[1].cost.starchips == 20 and c:member("packs")[1].cost.cards["1"] == 1 and c:member("packs")[1].price == nil, "set where it is")
    assert(Packs.get({password = "1"}, field("listed")) == false and Packs.get({}, field("listed")) == true, "listed, or by its password")
    for why, odd in pairs({id = {id = "a b", cards = list(1)}, both = {name = "B", cards = list(1), tiers = {}}, none = {name = "N"},
                           price = {name = "P", price = -1, cards = list(1)}, slots = {name = "S", cards = list(1), count = 5, slots = list("a")},
                           number = 5, list = list(1), heavy = {name = "H", cards = {["1"] = 1000000, ["2"] = 1}}}) do
        assert(Packs.problem(p, odd, 1), "left out: " .. why)
    end
    local bare = project({packs = list({cards = 5}, {tiers = {a = 5}})})
    Packs.set(bare, 1, "name", "Now")
    assert(bare:member("packs")[1].id == "pack", "one with no name has an id to keep")
    Packs.set_card(bare, 1, Packs.tiers(bare, bare:member("packs")[1])[1], 2, 1)
    assert(bare:member("packs")[1].cards[1] == "Kuriboh", "a pool that was none")
    Packs.set_tier(bare, 2, Packs.tiers(bare, bare:member("packs")[2])[1], "odds", 4)
    Packs.set_card(bare, 2, Packs.tiers(bare, bare:member("packs")[2])[1], 2, 1)
    assert(bare:member("packs")[2].tiers.a.odds == 4 and bare:member("packs")[2].tiers.a.cards[1] == "Kuriboh", "a tier that was none")
    local two = project({packs = list({name = "One", cards = list(1)}, {name = "one!", cards = list(1)})})
    assert(Packs.problem(two, two:member("packs")[2], 2):find("Another") and not Packs.problem(two, two:member("packs")[1], 1), "the second of one id")
    two = project({packs = list({name = "One"}, {name = "one!", cards = list(1)})})
    assert(Packs.problem(two, two:member("packs")[1], 1) and not Packs.problem(two, two:member("packs")[2], 2), "one left out takes no id")
    for why, odd in pairs({weight = {cards = {["1"] = -1}}, pool = {cards = 5}, tier = {tiers = {a = 5}}, odds = {tiers = {a = {odds = -1, cards = list(1)}}},
                           sum = {tiers = {a = {odds = 1000000, cards = list(1)}, b = {}}}, never = {tiers = {a = {odds = 0, cards = list(1)}}},
                           few = {cards = list(1, 2, 2), count = 3, duplicates = "unique_in_pack"}, empty = {cards = list(1), slots = list()},
                           both_prices = {cards = list(1), price = "x", cost = {starchips = 5}},
                           slot = {cards = list(1), slots = list("rare")}, mix = {cards = list(1), slots = list({tiers = {rare = 1}})},
                           nothing = {cards = list(1), slots = list({cards = list()})}}) do
        assert(Packs.problem(p, odd, 1), "left out: " .. why)
    end
    assert(not Packs.problem(p, {tiers = {a = {odds = 0, cards = list(1)}}, slots = list("a", {card = 1})}, 1), "by its slots")
    assert(not Packs.problem(p, {cards = list(1, 2, 3), count = 3, duplicates = "unique_in_pack"}, 1), "just enough of them")
    two = project({packs = list({name = "One", cards = list(1)}, {name = "one!", cards = list(1)})})
    assert(Packs.add(two) == 3 and Packs.id(two:member("packs")[3]) == "pack-3", "a new one")
    assert(Packs.add(two, 1) == 4 and Packs.id(two:member("packs")[4]) == "one-copy" and Packs.add(two, 1) == 5 and Packs.id(two:member("packs")[5]) == "one-copy-2", "copies")
    assert(Packs.move(two, 2, -1) == 1 and two:member("packs")[1].name == "one!" and Packs.move(two, 1, -1) == 1, "moved, not past the first")
    for _ = 1, 5 do Packs.remove(two, 1) end
    assert(two:member("packs") == nil, "none")
end

-- The tower: what it and each floor say, their opponent, deck and reward, and what the game leaves out.
do
    local function list(...) return setmetatable({...}, {__list = true}) end
    local function ordered(order, t) return setmetatable(t, {__order = order, __null = {}}) end
    local Tower = dofile((project_path:gsub("project%.lua$", "tower_rules.lua")))
    local pools = {count = 3, names = {[0] = "Unused", [1] = "Simon Muran", [2] = "Teana", [3] = "Jono"}}
    local function climbed(manifest) return Project.new(game, Names, "mods/x", "x", manifest, pools) end
    local function field(fields, key) for _, f in ipairs(fields) do if f.key == key then return f end end end
    local tower = ordered({"name", "music", "unlock", "floors", "zzz"},
        {name = "My Tower", music = 12, unlock = {wins = 3}, zzz = "unknown",
         floors = list(ordered({"duelist", "life_points"}, {duelist = 1, life_points = ordered({"opponent"}, {opponent = 4000})}),
                       ordered({"duelist"}, {duelist = "Teana"}))})
    local p = climbed({tower = tower})
    local function top() return p:member("tower") end
    local function one(at) return top().floors[at] end
    assert(Tower.get(top(), field(Tower.FIELDS, "name")) == "My Tower", "the tower's name as written")
    assert(Tower.get(top(), field(Tower.FIELDS, "label")) == "TOWER", "a field the file lacks is the game's")
    Tower.set(p, 0, "name", "Other")
    assert(top().name == "Other" and top().music == 12 and top().zzz == "unknown" and top().unlock.wins == 3,
           "a set keeps the rest: music, unlock, an unknown key")
    assert(tower.name == "My Tower" and #top().floors == 2, "and the file's own table is not changed")
    Tower.set(p, 0, "music", nil)
    assert(top().music == nil and top().name == "Other", "a value taken out")
    assert(Tower.get(one(1), field(Tower.FLOOR_FIELDS, "life_points.opponent")) == 4000, "a side of an object")
    assert(Tower.get(one(1), field(Tower.FLOOR_FIELDS, "life_points.player")) == 8000, "a side it does not give")
    Tower.set(p, 1, "field", "Forest")
    assert(one(1).field == "Forest" and one(1).duelist == 1, "a floor's field set, its duelist kept")
    Tower.set(p, 5, "field", "Sea")
    assert(#top().floors == 2, "no floor there: nothing is written")
    local function lp(value)
        local q = climbed({tower = {floors = list({duelist = 1, life_points = value})}})
        local function floor() return q:member("tower").floors[1] end
        Tower.set(q, 1, "life_points.player", 5000)
        local got = floor().life_points
        return got
    end
    assert(same(lp(3000), {player = 5000, opponent = 3000}), "one number: a side set makes an object, the other side kept")
    assert(same(lp(ordered({"player", "opponent"}, {player = 1000, opponent = 2000})), {player = 5000, opponent = 2000}),
           "one side set, the other kept")
    assert(same(lp(ordered({"player"}, {player = 1000})), {player = 5000}), "a side the file lacks is not added")
    assert(lp(ordered({"player", "opponent"}, {player = 5000, opponent = 5000})) == 5000, "both the same: one number")
    local floor = {duelist = 1, deck = ordered({"Kuriboh", "2", "Dark Hole", "Nobody"}, {Kuriboh = 20, ["2"] = 19, ["Dark Hole"] = 1, Nobody = 3}), reward = {cards = list("Tiny")}}
    local q = climbed({tower = {floors = list(floor)}})
    local function qf() return q:member("tower").floors[1] end
    local rows, total, broken = Tower.deck(q, qf())
    assert(total == 40 and #rows == 2 and rows[1].id == 2 and rows[1].copies == 39, "the deck by copies, a card by number and name as one")
    assert(broken == "Nobody", "a card that is none is the first line that is wrong: " .. tostring(broken))
    Tower.set_copies(q, 1, 2, 5)
    assert(qf().deck.Kuriboh == 5 and qf().deck["2"] == nil and qf().deck.Nobody == 3, "a card's copies set, its two spellings as one")
    Tower.set_copies(q, 1, 2, nil)
    assert(qf().deck.Kuriboh == nil and qf().deck.Nobody == 3, "and taken out")
    local as_list = climbed({tower = {floors = list({duelist = 1, deck = list(1, 1, 2)})}})
    local as_written = as_list:member("tower").floors[1].deck
    Tower.set_copies(as_list, 1, 1, 5)
    assert(as_list:member("tower").floors[1].deck == as_written and next(as_written, 3) == nil, "the very same list")
    assert(#as_list:member("tower").floors[1].deck == 3, "a deck written as a list of cards is left alone")
    local reward = {starchips = 50, card = "Kuriboh", cards = list("Tiny", "Kuriboh")}
    local chips, cards = Tower.reward(q, {reward = reward})
    assert(chips == 50 and #cards == 3 and cards[1].name == "Kuriboh" and cards[3].name == "Kuriboh", "the reward's starchips and cards, of \"card\" and \"cards\"")
    assert(Tower.reward(q, {reward = {starchips = "50"}}) == nil, "starchips not a number is none")
    Tower.set_reward_card(q, 1, 2, true)
    Tower.set_reward_card(q, 1, 2, true)
    assert(#select(2, Tower.reward(q, qf())) == 2 and qf().reward.cards[1] == "Tiny", "a reward card given once more is not written twice")
    -- A card in "card" and others in "cards": the game gives them all.
    local both = climbed({tower = {floors = list({duelist = 1, reward = {card = "Kuriboh", cards = list("Tiny"), starchips = 5}})}})
    local function given() return both:member("tower").floors[1].reward end
    Tower.set_reward_card(both, 1, 2, true)
    assert(given().card == "Kuriboh" and #given().cards == 1, "one that \"card\" gives is not given again in \"cards\"")
    Tower.set_reward_card(both, 1, 2, false)
    assert(given().card == nil and given().cards[1] == "Tiny" and given().starchips == 5, "taken out of \"card\", the rest kept")
    local a = climbed({tower = {floors = list({duelist = 1}, {duelist = 2}, {duelist = 3})}})
    assert(Tower.add(a) == 4 and Tower.add(a, 1) == 5 and Tower.floors(a)[5].duelist == 1, "add, and a copy of a floor")
    assert(Tower.add(a, 9) == 6 and Tower.floors(a)[6].duelist == nil, "a copy of none is an empty floor")
    assert(Tower.move(a, 1, 1) == 2 and Tower.floors(a)[2].duelist == 1 and Tower.floors(a)[1].duelist == 2, "move")
    assert(Tower.move(a, 1, -1) == 1 and Tower.move(a, #Tower.floors(a), 1) == #Tower.floors(a), "not past the first or the last")
    Tower.remove(a, 1)
    assert(#Tower.floors(a) == 5 and Tower.floors(a)[1].duelist == 1, "remove")
    assert(Tower.problem(p, 5) == "It is no floor: the game leaves it out", "a floor that is a number")
    assert(Tower.problem(p, {}) == "It has no duelist: the game leaves it out", "no duelist")
    assert(Tower.problem(p, {duelist = "Nobody"}):find("Nobody"), "nobody")
    assert(Tower.problem(p, {duelist = "other:1"}) == nil and Tower.warning(p, {duelist = "other:1"}), "another mod's identity: no problem, a warning")
    assert(Tower.tower_problem(climbed()) == nil, "no tower: no problem")
    local seven, none = climbed({tower = 7}), climbed()
    Tower.set(seven, 0, "name", "T")
    assert(seven:member("tower") == 7, "a tower that is none is not written over")
    Tower.set(none, 0, "drops", nil)
    assert(none:member("tower") == nil, "nothing taken out of no tower makes none")
    Tower.set(none, 0, "name", "T")
    assert(none:member("tower").name == "T", "a name before the first floor")
    assert(Tower.tower_problem(climbed({tower = {floors = 5}})), "\"floors\" that is a number")
    assert(Tower.tower_problem(climbed({tower = {floors = list({})}})), "no floor that can be fought")
    local many = climbed({tower = {floors = list()}})
    for _ = 1, 100 do many:set_member("tower", setmetatable({floors = list(table.unpack(Tower.floors(many), 1, 99))}, {__order = {"floors"}})) end
    local hundred = climbed({tower = {floors = list(table.unpack((function() local t = {} for i = 1, 100 do t[i] = {duelist = 1} end return t end)()))}})
    assert(Tower.tower_problem(hundred) == nil and Tower.warning(hundred), "100 floors: no problem, a warning")
    local function warned(value)
        local q = climbed({tower = {name = value.name, label = value.label, drops = value.drops, cheats = value.cheats,
                                    unlock = value.unlock, floors = list({duelist = 1})}})
        return Tower.warning(q)
    end
    assert(warned({}) == nil, "a right tower")
    assert(warned({name = string.rep("n", 64)}) and warned({name = string.rep("n", 63)}) == nil, "the name over 63 bytes")
    assert(warned({name = true}), "a name that is no text: the game uses the mod's id")
    assert(warned({label = string.rep("l", 32)}) and warned({label = string.rep("l", 31)}) == nil, "\"label\" over 31")
    assert(warned({drops = 0}) and warned({drops = "player"}) == nil, "\"drops\" of 0, and \"player\"")
    assert(warned({cheats = 41}) and warned({cheats = true}) == nil, "\"cheats\" of 41")
    assert(warned({unlock = {wins = 65536}}) and warned({unlock = {wins = 65535}}) == nil, "an unlock with wins 65536")
    assert(warned({unlock = {beat = "Nobody"}}) and warned({unlock = {beat = "other:1"}}) == nil, "an unlock with a duelist who is nobody")
    assert(warned({unlock = "Always"}) == nil and warned({unlock = "never"}), "with \"Always\", in any case")
    local function floor_warned(f)
        local q = climbed({tower = {floors = list(f)}})
        return Tower.warning(q, q:member("tower").floors[1])
    end
    assert(floor_warned({duelist = 1, field = "Mars"}), "a floor's field \"Mars\"")
    assert(floor_warned({duelist = 1, life_points = 0}), "life points 0")
    local short = {}
    for i = 1, 39 do short[i] = 1 end
    assert(floor_warned({duelist = 1, deck = list(table.unpack(short))}), "a deck of 39")
end

-- The map: the disc's two tables, the "data" patches over them, and what the game would stumble on.
do
    local function list(...) return setmetatable({...}, {__list = true}) end
    local function ordered(order, t) return setmetatable(t, {__order = order}) end
    local Map = dofile((project_path:gsub("project%.lua$", "map_rules.lua")))
    local function place(n)
        local p = {gate = 0, pitch = 100 + n, heading = n * 10, distance = 1000, target_x = -n, target_z = n,
                   marker_x = n, marker_y = n, confirm = 0, pad = 0, exits = {}}
        for i = 1, Map.EXITS do
            p.exits[i] = {condition = 0, x = 10 * i, y = 20 * i, buttons = 0x1000 * i, arrow = i - 1,
                          destination = (n + i) % 16, steps = 10, pad = 0}
        end
        return p
    end
    local blob = {} -- the disc's table: sixteen places, packed there
    for n = 1, Map.COUNT do blob[n] = Map.pack(place(n - 1)) end
    local disc = {before = table.concat(blob), after = table.concat(blob)}
    assert(#disc.before == 1056 and #disc.after == 1056, "two tables of sixteen 66-byte places")
    local function new(manifest) return Project.new(game, Names, "mods/x", "x", manifest) end
    local WA = "\\DATA\\WA_MRG.MRG;1"
    local START = Map.table_offset(8153)
    local read = Map.read(new(), disc)
    assert(Map.pack(read[3]) == Map.pack(place(2)), "no \"data\": the disc's own places")
    -- A camera number: one entry of "data", a run for each package, read back the same.
    local p = new()
    Map.set(p, disc, 3, "heading", 1234)
    local data = p:member("data")
    assert(#data == 1 and data[1].file == WA and #data[1].patch == 2, "one entry of \"data\", a run for both packages")
    assert(Map.runs(disc.before, blob[1]:sub(1, 0) .. table.concat((function()
        local out = {}
        for n = 1, Map.COUNT do out[n] = n == 3 and Map.pack((function()
            local q = place(2) q.heading = 1234 return q end)()) or blob[n] end
        return out
    end)()), START)[1].at == data[1].patch[1].at, "the first run where the heading is")
    local again = Map.read(p, disc)
    assert(again[3].heading == 1234 and again[4].heading == place(3).heading, "read back: the heading, and no other place")
    -- The disc's own number again: nothing left in "data".
    Map.set(p, disc, 3, "heading", place(2).heading)
    assert(p:member("data") == nil, "the disc's number: no \"data\"")
    -- A run of another file, a run over a table's edge, a "replace" and an entry with a key of its own stay as they are.
    local odd = ordered({"file", "patch", "note"}, {file = "\\SLUS_014.11;1", patch = list(ordered({"at", "bytes"}, {at = "0x10", bytes = "00"}))})
    local edge = ordered({"file", "patch"}, {file = WA, patch = list(ordered({"at", "bytes"}, {at = string.format("0x%X", START + 1054), bytes = "01 02 03 04"}))})
    local keyed = ordered({"file", "patch", "setting"}, {file = WA, patch = list(), setting = "map"})
    local whole = ordered({"file", "replace"}, {file = WA, replace = "wa.bin"})
    local p2 = new({data = list(odd, edge, whole, keyed)})
    local places = Map.read(p2, disc)
    assert(Map.pack(places[1]) == blob[1], "the odd runs change no place")
    local kept = select(3, Map.read(p2, disc))
    assert(kept[1] == odd and kept[2] == edge and kept[3] == whole, "kept as written, in their place")
    assert(kept[4].setting == "map" and #kept[4].patch == 0, "an entry with its own key keeps it, its empty patch")
    assert(p2:member("data")[2] == edge, "and the file's own table is not changed")
    Map.set(p2, disc, 3, "heading", 1234)
    assert(p2:member("data")[1] == odd and p2:member("data")[2] == edge, "a change keeps them in their place")
    -- set_exit, and a reset that keeps another place's change.
    local p3 = new()
    Map.set_exit(p3, disc, 1, 2, "destination", 7)
    assert(Map.read(p3, disc)[1].exits[2].destination == 7, "set_exit: the arrow's number")
    Map.set(p3, disc, 5, "pitch", 5)
    Map.reset(p3, disc, 5)
    assert(Map.read(p3, disc)[1].exits[2].destination == 7 and not Map.changed(p3, disc, 5), "a reset place is the disc's, the other stays")
    assert(Map.changed(p3, disc, 1) and not Map.changed(p3, disc, 2), "changed: one place, not another")
    -- Conditions.
    for _, case in ipairs({{0, "always", 0}, {84, "set", 84}, {0x8000 + 84, "clear", 84}}) do
        local kind, flag = Map.condition(case[1])
        assert(kind == case[2] and flag == case[3] and Map.condition_value(kind, flag) == case[1],
               "condition " .. case[1] .. ": " .. kind .. " " .. flag)
    end
    -- Problems: a place changed, then what the game would stumble on.
    local function hurt(n, change)
        local q = new()
        local e = place(n) e = change(e) or e
        Map.set(q, disc, n + 1, "gate", e.gate)
        Map.put(q, disc, (function() local all = Map.read(q, disc) all[n + 1] = e return all end)())
        return Map.problems(q, disc, n + 1)
    end
    local function told(n, change)
        local out = {}
        for _, each in ipairs(hurt(n, change)) do out[#out + 1] = each.text end
        return table.concat(out, " | ")
    end
    local function first(n, change) local e = place(n) change(e) return e end
    assert(told(0, function(e) e.exits[1].steps = 0 return e end):find("0 frames"), "an arrow with 0 steps")
    assert(told(0, function(e) e.exits[1].destination = 17 return e end):find("leads to 17"), "an arrow to 17")
    assert(told(0, function(e) e.exits[1].destination = 0 return e end):find("back to this place"), "an arrow to its own place")
    assert(told(0, function(e) e.exits[2].buttons = 0 return e end):find("never taken"), "an arrow with no direction")
    assert(told(0, function(e)
        e.exits[1].destination = 5 e.exits[1].buttons = 0x1000 e.exits[2].destination = 6 e.exits[2].buttons = 0x1000
        return e
    end):find("never taken while arrow 1"), "an arrow behind another")
    assert(told(10, function(e) e.marker_x = 400 return e end):find("marker at 400"), "a town marker off the screen")
    assert(#Map.problems(new(), disc, 3) == 0, "the disc's own place: no problem")
    -- Unreachable: no way out of another place leads there.
    local all = Map.read(new(), disc)
    assert(#Map.unreachable(all) == 0, "every place of this disc can be reached")
    -- Place 5 has an arrow of 1, 2, 3 and 4 to it: with the last of them gone it is told, though it is the disc's own itself.
    local cut = new()
    for n = 1, 3 do Map.set_exit(cut, disc, n + 1, 5 - n, "destination", Map.NO_EXIT) end
    assert(#Map.problems(cut, disc, 6) == 0, "an arrow still leads there")
    Map.set_exit(cut, disc, 5, 1, "destination", Map.NO_EXIT)
    local said = Map.problems(cut, disc, 6)
    assert(#said == 1 and said[1].text:find("leads here any more") and not Map.changed(cut, disc, 6), "a place cut off")
    assert(#Map.problems(cut, disc, 7) == 0, "and no other")
    for n = 1, Map.COUNT do
        for _, e in ipairs(all[n].exits) do e.destination = Map.NO_EXIT end
        all[n].confirm = 0
    end
    all[1].exits[1].destination = 4
    local none = Map.unreachable(all)
    local seen = {} for _, n in ipairs(none) do seen[n] = true end
    assert(not seen[4] and seen[5], "unreachable: what an arrow leads to is not in it")
end


-- The list of a monster's effects: kept as the file has it, whatever it holds, and set whole.
do
    local odd = {{when = "summon", ["do"] = "boost", attack = 5, mine = {1, {a = true}}}, 7, "x"}
    setmetatable(odd, {__list = true}) -- as push_json marks one
    local p = project({cards = {{replace = 1, monster_effects = odd}}})
    assert(p:monster_effects(1) == odd and p:is_changed(1) and not p:unsaved(), "read")
    p:set(1, "attack", 10)
    assert(p:fields(1).monster_effects == odd, "kept beside a change")
    p:set(1, "monster_effects", {})
    assert(same(p:fields(1).monster_effects, {}) and p:is_changed(1), "none at all")
    p:set(1, "monster_effects", nil)
    assert(p:fields(1).monster_effects == nil and p:monster_effects(2) == nil, "nothing said")
    local null = setmetatable({replace = 1, monster_effects = false}, {__null = {monster_effects = true}, __order = {"replace", "monster_effects"}})
    assert(same(project({cards = {{replace = 1, monster_effects = odd}, null}}):monster_effects(1), {}), "a null is none")
    for _, wrong in ipairs({"x", 5, true, false, {when = "summon"}}) do
        assert(project({cards = {{replace = 1, monster_effects = odd}, {replace = 1, monster_effects = wrong}}}):monster_effects(1) == odd,
               "what is no list leaves the earlier entry's")
    end
    local r = project({cards = {{replace = 1, monster_effects = odd}}})
    r:reset(1)
    assert(r:monster_effects(1) == nil and r:unsaved() and not r:is_changed(1), "as on the disc")
end

-- What an equip adds: cards 1 to 3 made equips, 3 playing as 2.
do
    local cards = {{replace = 1, type = "Equip"}, {replace = 2, type = "Equip"}, {replace = 3, type = "Equip", effect = 2}}
    local function opened(equips, default) return project({cards = cards, equips = equips, equip_bonus_default = default}) end
    local function adds(p, equip, attack, defense, what)
        local a, d = p:equip_bonus(equip)
        assert(a == attack and d == defense, what .. ": " .. tostring(a) .. " " .. tostring(d))
    end
    -- The list as a Save leaves it, read again: the same for every equip.
    local function again(p, what)
        local q = opened(p:equip_list_with(p:equip_edits()))
        q.bonus_default = p.bonus_default
        for equip = 1, 3 do
            local a, d = p:equip_bonus(equip)
            adds(q, equip, a, d, what .. ", read again, " .. equip)
        end
        return q
    end
    adds(opened(), 1, 500, 500, "the disc's")
    adds(opened(nil, 700), 1, 700, 700, "the mod's for every one")
    adds(opened(nil, 40000), 1, 500, 500, "past the most")
    local p = opened({{card = 1, bonus = 100}, {card = 1, bonus_attack = 300}, {card = 2, bonus = -50, bonus_if = {Dragon = 9}},
                      {card = 1, bonus = "x"}, {card = 4, bonus = 1}})
    adds(p, 1, 300, 100, "the latest that says something of each")
    adds(p, 3, -50, -50, "as the card it plays as")
    assert(p:bonus_changed(1) and not p:bonus_changed(3) and p:is_changed(1) and not p:unsaved(), "its own, or not")
    assert(p:bonus_by_type(2) and p:bonus_by_type(3) and not p:bonus_by_type(1), "by type too")
    p:set_equip_bonus(2, 10, 20)
    adds(p, 2, 10, 20, "set")
    adds(p, 3, 10, 20, "and the one that plays as it")
    assert(p:unsaved(), "to save")
    local list = p:equip_list_with(p:equip_edits())
    assert(#list == 5 and list[3].bonus == nil and list[3].bonus_attack == 10 and list[3].bonus_if.Dragon == 9, "in its place, its bonus_if too")
    again(p, "set")
    p:set_equip_bonus(2, -50, -50)
    assert(not p:unsaved(), "set back")
    p:set_equip_bonus(3, 900, 900)
    adds(p, 3, 900, 900, "its own, over the card it plays as")
    adds(p, 2, -50, -50, "which keeps its")
    again(p, "its own")
    p:set_equip_bonus(2, 1, 1)
    adds(p, 3, 900, 900, "still its own")
    again(p, "both")
    p:set_equip_bonus(1)
    adds(p, 1, 500, 500, "none of its own")
    assert(not p:bonus_changed(1), "as the disc's")
    list = p:equip_list_with(p:equip_edits())
    for _, entry in ipairs(list) do assert(entry.card ~= 1, "its entries of a bonus alone are gone") end
    again(p, "none")
    -- A new one goes before the author's bonus by type.
    local q = opened({{card = 1, bonus_if = {Dragon = 9}}})
    q:set_equip_bonus(1, 70000, 0)
    adds(q, 1, 32767, 0, "held at the most")
    list = q:equip_list_with(q:equip_edits())
    assert(#list == 2 and list[1].bonus_attack == 32767 and list[2].bonus_if.Dragon == 9, "before it")
    q:reset(1)
    assert(not q:bonus_changed(1) and q:type_of(1) == 0, "as on the disc, no equip")
    q:set(1, "type", 23)
    adds(q, 1, 500, 500, "an equip again")
    -- Beside a change of the pairs, and after a Save.
    q:set_equip_bonus(1, 5, 5)
    q:set_equip(1, 5, true)
    local saved
    assert(q:save(function(...) saved = select(6, ...) return true end))
    assert(#saved == 1 and #saved.steps == 2 and saved.steps[1].at == 0 and saved.steps[1].card == 1 and saved.steps[2].at == 1, "both are handed")
    adds(q, 1, 5, 5, "after the Save")
    assert(not q:unsaved() and q:equip_bonus(1) == 5, "with nothing left to save")
    assert(q:save(function(...) saved = select(6, ...) return true end) and saved.steps == nil, "nor handed again")
    -- A card that is no equip any more: its bonus is kept, and not written.
    q:set_equip_bonus(1, 8, 8)
    q:set(1, "type", 0)
    assert(#q:bonus_cards() == 0 and q:save(function(...) saved = select(6, ...) return true end) and saved.steps == nil, "not written")
    assert(not q:unsaved(), "nor anything left to save")
    q:set(1, "type", 23)
    adds(q, 1, 8, 8, "kept for the type given back")
    assert(q:unsaved(), "to save then")
    -- A null in the list keeps its place, through a Save of a pair and then of a bonus.
    local holes = opened({false, {card = 1, bonus = 100}, {card = 2, bonus = 200}})
    holes:set_equip(1, 5, true)
    assert(holes:save(function(...) saved = select(6, ...) return true end) and saved.steps == nil, "a pair alone")
    holes:set_equip_bonus(2, 7, 7)
    assert(holes:save(function(...) saved = select(6, ...) return true end))
    assert(#saved.steps == 4 and saved.steps[1].entry == false and saved.steps[3].at == 3 and saved.steps[3].points[1] == 7, "the third of the file's")
    adds(holes, 1, 100, 100, "the other as it was")
    -- A card with a lower number than the one it plays as, both new.
    local low = project({cards = {{replace = 1, type = "Equip", effect = 3}, {replace = 3, type = "Equip"}}})
    low:set_equip_bonus(1, 900, 900)
    low:set_equip_bonus(3, 5, 5)
    adds(low, 1, 900, 900, "its own")
    adds(low, 3, 5, 5, "and the other's")
    local gated = project({cards = cards, settings = {{key = "hard"}}, equips = {{card = 1, bonus = 9, setting = "hard"}}})
    adds(gated, 1, 500, 500, "a setting's is not read")
end

-- --- drops ----------------------------------------------------------------

-- The disc's decks have the 16 cards a deck test needs to stay over the game's 14, but Jono's has 10 only.
local RETAIL_DECK = {}
for card = 1, 16 do RETAIL_DECK[card] = 128 end
local DISC_POOLS = {
    [1] = {pow = {[1] = 1000, [2] = 1048}, bcd = {[2] = 2048}, tec = {[3] = 2048}, deck = RETAIL_DECK},
    [2] = {pow = {[4] = 2048}, bcd = {[5] = 1024, [6] = 1024}, tec = {[5] = 1024, [6] = 1024}, deck = RETAIL_DECK},
    [3] = {pow = {[1] = 2048}, bcd = {[1] = 2048}, tec = {[1] = 2048}, deck = {[1] = 204, [2] = 204, [3] = 204,
        [4] = 204, [5] = 204, [6] = 204, [7] = 204, [8] = 204, [9] = 204, [10] = 208}},
}
local disc_reads = 0
local pools = pools_path and {count = 3, names = {[0] = "Unused", [1] = "Simon Muran", [2] = "Teana", [3] = "Jono"},
    apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,
    disc = function(opponent, pool)
        disc_reads = disc_reads + 1
        return (DISC_POOLS[opponent] or {})[pool]
    end}

local function pooled(manifest) return Project.new(game, Names, "mods/x", "x", manifest, pools) end

local function drops_tests()
    local p = pooled()
    assert(p:opponents() == 3 and p:opponent_name(1) == "Simon Muran", "the opponents and their names")
    assert(p:opponent_of("simon muran") == 1 and p:opponent_of("2") == 2, "an opponent by name or number")
    assert(p:opponent_of("Nobody") == nil, "an unknown opponent is none")
    local reads = disc_reads
    assert(p:disc_pool(1, "pow")[1] == 1000 and p:disc_pool(1, "pow")[1] == 1000 and disc_reads == reads + 1,
           "the disc's pool is read once")
    assert(not p:pool_changed(1, "pow") and not p:unsaved(), "untouched, the pool is the disc's and nothing is unsaved")

    p:set_weight(1, "pow", 2, 500)
    assert(p:pool(1, "pow")[2] == 500, "the weight set")
    assert(p:pool(1, "pow")[1] == 1548, "the rest scaled as the port scales them")
    assert(p:pool_changed(1, "pow") and p:opponent_changed(1) and p:unsaved(), "a change, unsaved")
    local edit = p:drop_edit(1, "pow")
    assert(edit and edit[2] == 500 and not edit.replace, "the shortest edit lists the card")
    -- What Save writes names the cards the author edited and no other, though card 1 alone would do as well.
    local function only(project, want, text)
        local now = project:drop_edit(1, "pow")
        for card, weight in pairs(want) do assert(now[card] == weight, text .. ": card " .. card) end
        for card in pairs(now) do assert(want[card], text .. ": " .. tostring(card) .. " was not asked for") end
    end
    only(p, {[2] = 500}, "one card edited")
    local again = pooled({drops = {["Simon Muran"] = {pow = {["2"] = 500}}}})
    again:set_weight(1, "pow", 3, 20)
    only(again, {[2] = 500, [3] = 20}, "a card added to a mod that has one, whose weight stays as written")
    assert(again:pool(1, "pow")[2] == 500, "and is shown so")
    again:set_weight(1, "pow", 3, 2048) -- as much as the pool has: the mod's own card is still one of the two
    local all = again:pool(1, "pow")
    only(again, {[2] = all[2], [3] = all[3]}, "a weight as big as the pool")
    assert(all[2] > 0 and all[1] == nil and all[2] + all[3] == 2048, "shared by the author's cards")
    again:set_weight(1, "pow", 3, 20)
    only(again, {[2] = 500, [3] = 20}, "and back")
    local whole = pooled({drops = {["Simon Muran"] = {pow = {["1"] = 100, ["2"] = 300}}}})
    whole:set_weight(1, "pow", 3, 20)
    assert(whole:pool(1, "pow")[3] == 20, "a mod that lists all the pool has: the weight typed is the weight")
    -- The list: what the mod does comes first and says so, by number; the rest, only scaled, by weight and unmarked.
    local function listed(project, want, text)
        local cards, marks = project:pool_cards(1, "pow")
        local got = {}
        for _, card in ipairs(cards) do got[#got + 1] = card .. (marks[card] and " " .. marks[card] or "") end
        assert(table.concat(got, ", ") == want, text .. ": " .. table.concat(got, ", "))
    end
    listed(pooled(), "2, 1", "an untouched pool is by weight")
    listed(again, "2 changed, 3 added, 1", "what the mod has and what the screen adds")
    again:take_out(1, "pow", 2)
    listed(again, "2 taken out, 3 added, 1", "a card of the disc taken out stays in the list")
    again:set_weight(1, "pow", 2, 700)
    listed(again, "2 changed, 3 added, 1", "and comes back with a weight")
    again:take_out(1, "pow", 3)
    listed(again, "2 changed, 1", "one the mod added and took out is gone")
    again:reset_pool(1, "pow")
    listed(again, "2, 1", "as on the disc, nothing is marked")
    again:set_weight(1, "pow", 3, 20)
    only(again, {[3] = 20}, "a card added after the pool was put back")
    again:take_out(1, "pow", 3)
    assert(again:drop_edit(1, "pow") == nil, "a card added and taken out leaves nothing to write")

    p:take_out(1, "pow", 1)
    assert(p:pool(1, "pow")[1] == nil, "a card taken out")
    p:reset_pool(1, "pow")
    assert(not p:pool_changed(1, "pow") and not p:unsaved(), "as on the disc again, nothing unsaved")

    local q = pooled({drops = {["SIMON MURAN"] = {pow = {["2"] = 100, replace = true}, bcd = 5},
                               Nobody = {pow = {[1] = 1}}}})
    assert(q:pool(1, "pow")[2] == 2048 and q:pool(1, "pow")[1] == nil,
           "a pool read by name, its card by number, made as the port makes it")
    assert(not q:pool_changed(1, "bcd"), "what the editor cannot read is not shown")

    -- A weight past 16 bits is what the game keeps: 65535 (tables.c read_pool, 0xFFFF), then scaled as it does.
    local big = pooled({drops = {["SIMON MURAN"] = {pow = {[1] = 70000, [2] = 30000}}}})
    local capped_pool = Pools.apply(p:disc_pool(1, "pow"), {[1] = 65535, [2] = 30000}, false, false)
    assert(Pools.same(big:pool(1, "pow"), capped_pool), "a weight of 70000 is the 65535 the game keeps")
    assert(not Pools.same(big:pool(1, "pow"), Pools.apply(p:disc_pool(1, "pow"), {[1] = 70000, [2] = 30000}, false, false)),
           "not the number as it is written")

    -- The loader applies every entry in turn, in the file's order (tables.c read_pool_table, Json_At): "all" is no
    -- earlier than a named entry written before it. yfm.project.read gives that order in the table's metatable
    -- (editor_data.c push_json), as Lua's table does not keep it.
    local in_file_order = setmetatable(
        {["SIMON MURAN"] = {pow = {replace = true, [1] = 2048}}, all = {pow = {[2] = 512}}},
        {__order = {"SIMON MURAN", "all"}})
    local ordered = pooled({drops = in_file_order})
    -- The named entry first: card 1 alone at 2048; then "all" gives card 2 512, and card 1 the rest.
    assert(ordered:pool(1, "pow")[2] == 512 and ordered:pool(1, "pow")[1] == 1536,
           "the file's order, not \"all\" first")
    local sorted = pooled({drops = {["SIMON MURAN"] = {pow = {replace = true, [1] = 2048}},
                                    all = {pow = {[2] = 512}}}})
    assert(sorted:pool(1, "pow")[2] == nil and sorted:pool(1, "pow")[1] == 2048,
           "while a table without the file's order reads \"all\" first")
    -- Within one opponent's object too: "pow" and "S/A-POW" are one pool, applied in the file's order
    -- (tables.c read_pool_table reads each member in turn, the pool named by its spelling).
    local spelled = setmetatable(
        {["SIMON MURAN"] = setmetatable({["S/A-POW"] = {replace = true, [1] = 2048}, pow = {[2] = 512}},
                                        {__order = {"S/A-POW", "pow"}})}, {__order = {"SIMON MURAN"}})
    local in_order = pooled({drops = spelled})
    -- "S/A-POW" first: card 1 alone at 2048; then "pow" gives card 2 512, and card 1 the rest.
    assert(in_order:pool(1, "pow")[2] == 512 and in_order:pool(1, "pow")[1] == 1536,
           "two spellings of one pool apply in the file's order")
    local other_order = pooled({drops = {["SIMON MURAN"] = setmetatable(
        {["S/A-POW"] = {replace = true, [1] = 2048}, pow = {[2] = 512}}, {__order = {"pow", "S/A-POW"}})}})
    assert(other_order:pool(1, "pow")[2] == nil and other_order:pool(1, "pow")[1] == 2048,
           "and the other way round when the file has them so")

    -- The loader applies every entry in turn: "all" to each opponent, then the others.
    local r = pooled({drops = {["SIMON MURAN"] = {pow = {["2"] = 100, replace = true}},
                               all = {pow = {[1] = 512}}, Teana = {bcd = {[4] = 1024}}}})
    assert(r:pool(1, "pow")[2] == 2048 and r:pool(1, "pow")[1] == nil,
           "an all entry scales every opponent's pool, then the named one's replace applies")
    assert(r:pool(2, "pow")[1] == 512, "all reaches every opponent")
    assert(r:pool(2, "bcd")[4] == 1024 and r:pool(2, "bcd")[5] == 512, "a named opponent's entry, the rest scaled")

    local writes = {}
    q:set_weight(2, "tec", 5, 200)
    q:save(function(folder, name, cards, drops) writes[#writes + 1] = {folder, name, cards, drops} return true end)
    -- Save gives one item per pool edit: {opponent =, pool =, body =, own =, also =} (mod_project.c writes it).
    local function written_pool(list, opponent, pool)
        for _, item in ipairs(list or {}) do
            if item.opponent == opponent and item.pool == pool then return item end
        end
    end
    local tec = written_pool(writes[1][4], 2, "tec")
    assert(tec and tec.body[5] == 200, "the drops are written with the cards")
    assert(written_pool(writes[1][4], 1, "pow") == nil, "a pool left as the file has it is not written again")
    assert(tec.pow == nil, "and another pool of the same opponent is not")
    assert(not q:unsaved(), "after a save nothing is unsaved")

    -- The game applies the file's entries in turn ("all", then the named one: tables.c read_pool_table and
    -- Tables_PoolFor), so what Save writes for a duelist must, applied after what comes before it, give
    -- exactly what the screen showed.
    local s = pooled({drops = {all = {pow = {replace = true, [1] = 2048}}, ["SIMON MURAN"] = {pow = {[2] = 300}}}})
    s:set_weight(1, "pow", 3, 400)
    local shown = {}
    for card, weight in pairs(s:pool(1, "pow")) do shown[card] = weight end
    local written
    s:save(function(folder, name, cards, drops) written = drops return true end)
    local again = pooled({drops = {all = {pow = {replace = true, [1] = 2048}}, ["SIMON MURAN"] = {pow = written[1].body}}})
    assert(same(again:pool(1, "pow"), shown), "the written entry gives what was shown, after \"all\"")

    -- A card the disc lacks (a mod's card): the game may know it by name (tables.c read_pool, Cards_Named) and
    -- this editor cannot, so it is kept, not dropped: Save writes it back as the file had it.
    local kept = pooled({drops = {["SIMON MURAN"] = {pow = {["New Card"] = 100, [2] = 512}}}})
    assert(kept:pool(1, "pow")[2] ~= nil and kept:pool(1, "pow")["New Card"] == nil,
           "a card the disc lacks is not in the pool")
    local kept_writes = {}
    kept:set_weight(1, "pow", 2, 700)
    kept:save(function(folder, name, cards, drops) kept_writes[#kept_writes + 1] = drops return true end)
    assert(kept_writes[1][1] and kept_writes[1][1].body, "the pool is written")
    assert(kept_writes[1][1].body["New Card"] == 100, "and the card the disc lacks with it")
    -- Untouched, it writes nothing; put back as the disc has it, it is still kept.
    local untouched = pooled({drops = {["SIMON MURAN"] = {pow = {["New Card"] = 100}}}})
    local untouched_writes = {}
    untouched:save(function(folder, name, cards, drops) untouched_writes[#untouched_writes + 1] = drops return true end)
    assert(next(untouched_writes[1]) == nil, "a pool only of a card the disc lacks is not written again")
    untouched = pooled({drops = {["SIMON MURAN"] = {pow = {["New Card"] = 100, [2] = 512}}}})
    untouched:set_weight(1, "pow", 2, 0)
    untouched:reset_pool(1, "pow")
    untouched:save(function(folder, name, cards, drops) untouched_writes[#untouched_writes + 1] = drops return true end)
    assert(untouched_writes[2][1].body["New Card"] == 100, "as on the disc again, the card the disc lacks stays")
end

-- A change of the mod's duelists gives names to others: it is refused while it would undo a pool edit not saved.
local function duelist_pools_tests()
    local p = pooled({id = "x", duelists = {{id = "r", replace = "Simon Muran"}, {id = "a", copy = "Jono", name = "Zed"}},
                      drops = {Teana = {pow = {[1] = 300}}, ["x:a"] = {pow = {[2] = 400}}}})
    assert(same(p:opponent_list(), {1, 2, 3, "x:a"}) and p:opponent_name("x:a") == "Zed", "the added one is listed last")
    assert(p:pool("x:a", "pow")[2] == 400 and p:pool("x:a", "bcd")[1] == 2048, "its own pool, and its base's")
    p:set_weight(2, "pow", 3, 500)
    local shown = p:pool(2, "pow")
    local done, why = p:set_duelist_name("r", "Teana")
    assert(done == false and why and why:find("Teana", 1, true), "Teana's entry would be Simon Muran's: refused, with why")
    assert(p:opponent_name(1) == "Simon Muran" and same(p:pool(2, "pow"), shown) and p:unsaved(), "and all is as it was")
    assert(p:set_duelist_name("r", "Other"), "a name that moves no entry is taken")
    assert(p:save(function() return true end), "saved")
    assert(p:set_duelist_name("r", "Teana"), "with nothing unsaved it is taken")
    assert(p:pool(1, "pow")[3] == 500 and p:pool(2, "pow")[4] == 2048, "and the entry is Simon Muran's, as the game reads it")
    -- An identity with the letters of "all" is every opponent's to the game, so that duelist has no pools of its own.
    assert(#pooled({id = "a", duelists = {{id = "ll", copy = "Jono"}}}):opponent_list() == 3, "a:ll is not listed")
    -- A name two of them have is the one's that gets the lower place, and the game keeps 31 bytes of a name.
    local long = string.rep("n", 40)
    local placed = pooled({id = "x", duelists = {{id = "a", copy = "Jono", name = "Boss", slot = "50"},
                                                 {id = "b", copy = "Teana", name = "Boss"}, {id = "c", copy = "Jono", name = long}}})
    assert(placed:opponent_of("Boss") == "x:b", "one that asks for a high place comes after the others")
    for slot, first in pairs({["50.0"] = "x:a", ["5e1"] = "x:a", ["50 x"] = "x:a", [" 0x32 "] = "x:b", ["+50"] = "x:b"}) do
        local asked = pooled({id = "x", duelists = {{id = "a", copy = "Jono", name = "Boss", slot = slot},
                                                    {id = "b", copy = "Teana", name = "Boss"}}})
        assert(asked:opponent_of("Boss") == first, "a slot in quotes is a whole number or none: " .. slot)
    end
    assert(placed:opponent_of(long:sub(1, 31)) == "x:c" and placed:opponent_of(long) == nil, "a name cut short")
    -- Deck Build's name is its own, and so is the identity of an entry without an id, which the screens do not list.
    local own = pooled({id = "x", duelists = {{copy = "Jono", name = "Shadow"}, {id = "a", copy = "Jono", name = "Unused"},
                                              {id = "b", copy = "Jono", name = "x:#0"}}})
    assert(own:opponent_of("Unused") == nil and own:opponent_of("x:#0") == nil, "neither is the added one's of that name")
    -- One that goes takes its edits with it; made again, it has what the file has.
    p:set_weight("x:a", "pow", 3, 600)
    assert(p:remove_duelist("a") and #p:opponent_list() == 3, "the added one is removed, its edit too")
    assert(p:add_duelist(3, "a") and p:pool("x:a", "pow")[3] == nil and p:pool("x:a", "pow")[2] == 400, "and added again")
end

-- Names as the C compares them: a card's, a type's and an opponent's by their ASCII letters and digits; an attribute's
-- and a guardian star's by those of other alphabets too, or another mod's "Fir\u{e9}" would be saved as the disc's.
local function names_tests()
    local p = Project.new(game, Names, "mods/x", "x", {cards = {
        {replace = 1, attribute = "Fire\u{e9}", stars = {"Sun\u{2605}", "Mars"}},
        {replace = 2, attribute = "Non\u{e9}"}, {replace = 3, attribute = "fi-re"}}})
    p:set(1, "attack", 1234)
    p:set(2, "attack", 1234)
    p:set(3, "attack", 1234)
    local one, two, three = p:fields(1), p:fields(2), p:fields(3)
    assert(one.attribute == "Fire\u{e9}" and one.stars[1] == "Sun\u{2605}", "another mod's attribute and star are kept")
    assert(two.attribute == "Non\u{e9}", "and one that only looks like none")
    assert(three.attribute ~= "fi-re", "while the disc's is known by its letters")
    assert(p:number_of("time:wizard") == nil, "a name with a colon is a mod's card, never the disc's")
end

-- --- searching -------------------------------------------------------------
--
-- A search lists the card whose number is exactly the text and the names that begin with it first,
-- then the names with a word that begins with it, then the rest, each group by card number: a name is
-- ranked by project.lua ranked().
local SEARCH_CARDS = {
    "The Bewitching Phantom Thief",  -- 1: "witch" inside a word
    "Witch's Apprentice",            -- 2: a word (not after the apostrophe)
    "Dark Witch",                    -- 3: a word
    "Witch of the Black Forest",      -- 4: begins with it
    "Kuwagata \u{e9}l\u{e9}ment",     -- 5: an accented name
    "Sand Witch",                    -- 6: a word
    "Kuriboh",                       -- 7: no match
}
local function searched()
    local cards = {count = #SEARCH_CARDS, disc = function(id) return {name = SEARCH_CARDS[id], type = 0} end}
    return Project.new(cards, Names, "mods/x", "x")
end
local function listed(p, wanted) return table.concat(p:search(wanted), ",") end

-- How near a name is to a search, read off its place among names of each kind: 1, 2, 3 or nil.
local function near(p, name, wanted)
    local names = {"q" .. wanted, name, "q " .. wanted, wanted .. "q"}
    for place, id in ipairs(p:ranked(4, function(i) return names[i] end, wanted)) do
        if id == 2 then return place == 4 and 3 or place end
    end
end

local function search_tests()
    local p = searched()
    -- The names that begin with it (2, 4, by number), then a word's start (3, 6), then inside a word (1).
    assert(listed(p, "witch") == "2,4,3,6,1", "the search's order: " .. listed(p, "witch"))
    assert(listed(p, "WITCH") == "2,4,3,6,1", "in any case")
    assert(listed(p, "phant") == "1", "inside a word: " .. listed(p, "phant"))
    -- An apostrophe starts no word: "s" in "Witch's" is inside one, but "Sand" begins with it.
    assert(near(p, "Witch's Apprentice", "s") == 3, "an apostrophe starts no word")
    assert(near(p, "Sand Witch", "s") == 1, "a space does")
    -- Two names of one group, by number.
    assert(listed(p, "witch") :find("3,6") == 5, "a group by number: " .. listed(p, "witch"))
    -- Empty: everything, by number.
    assert(listed(p, "") == "1,2,3,4,5,6,7", "an empty search lists all: " .. listed(p, ""))
    -- An accented name: the bytes of 0x80 and more are letters, so a letter after one is inside a word...
    assert(near(p, SEARCH_CARDS[5], "l") == 3, "a letter after an accented one is no word start")
    -- ... while the name is found all the same.
    assert(listed(p, "ment") == "5", "an accented name is found: " .. listed(p, "ment"))
    assert(listed(p, "zzz") == "", "no match: " .. listed(p, "zzz"))
    -- The number exactly typed comes first, whatever its name's rank.
    local numbers = Project.new({count = 2, disc = function(id) return {name = id == 2 and "Bewitch" or "Witch"} end},
                                Names, "mods/x", "x")
    assert(listed(numbers, "2") == "2", "the exact number first: " .. listed(numbers, "2"))
    assert(listed(numbers, "witch") == "1,2", "and the names by rank: " .. listed(numbers, "witch"))
    -- Every occurrence counts: the first is inside a word, a later one begins a word.
    assert(near(numbers, "Bewitch Witch", "witch") == 2, "a later occurrence begins a word")
    local whole = {"Fortress Whale's Oath", "Old Fortress Whale", "Fortress Whale"}
    -- A number as the lists write it ("004  Baby Dragon") finds its card too, and a name that begins with a 0 is still found.
    do
        local shown = {"Alpha", "Beta", "Gamma", "Delta", "Echo", "Fox", "Golf", "Hotel", "India", "007 Agent"}
        local function first(wanted) return project(nil):ranked(10, function(i) return shown[i] end, wanted)[1] end
        assert(first("4") == 4 and first("004") == 4 and first("04") == 4, "4, 004 and 04 are card 4")
        assert(first("010") == 10 and first("10") == 10, "a 0 at the end counts")
        assert(first("007") == 7, "card 7 first")
        assert(project(nil):ranked(10, function(i) return shown[i] end, "007")[2] == 10, "then the name that begins so")
        assert(first("0") == 10 and first("000") == nil, "no card is 0")
    end
    local found = numbers:ranked(3, function(i) return whole[i] end, "Fortress Whale")
    assert(found[1] == 3 and found[2] == 1 and found[3] == 2, "a whole name comes before a longer one of a lower number")
end

-- --- fusions --------------------------------------------------------------
--
-- The disc's table is the reader's list, rows {low, high, result}, each card named by
-- yfm.cards.disc. The mod's "fusions" is the game's own list of rules (notes/gameplay-tables.md).
-- Reads run in order, as the game applies them: a with rule sets its pair (null: never), a
-- remove takes a result's recipes away, a remove of all takes the disc's table away.

-- The disc's fusions of this test's cards: 1 + 2 = 3, 2 + 4 = 5, and 3 + 4 = 5 under two records.
local DISC_FUSIONS = {{1, 2, 3}, {2, 4, 5}, {3, 4, 5}, {3, 4, 5}}
local function disc_fusions(limit)
    local out = {}
    for i = 1, math.min(#DISC_FUSIONS, limit or #DISC_FUSIONS) do out[i] = DISC_FUSIONS[i] end
    return out
end

-- A project of this test's cards, with the disc's fusions (and no pools: fusions need none).
local function fused(manifest)
    local cards_with_fusions = {count = game.count, disc = game.disc, fusions = disc_fusions}
    return Project.new(cards_with_fusions, Names, "mods/x", "x", manifest)
end

local function row_of(p, a, b)
    for _, each in ipairs(p:fusion_rows()) do
        if each.a == a and each.b == b then return each end
    end
end

local function fusion_tests()
    local p = fused()
    assert(#p:fusion_rows() == 3, "the disc's pairs, one row each")
    local row = p:fusion_rows()[1]
    assert(row.a == 1 and row.b == 2 and row.result == 3 and not row.mod, "a disc row: its cards and what it makes")
    assert(p:fusion_name(1) == "Blue-eyes White Dragon", "a card by its name")

    -- A mod's rule over the disc's: the same pair, what it makes now; another is forbidden (a null
    -- result: a false is a boolean, which the game drops, tested below). A null reaches Lua as false,
    -- its name kept in the rule's metatable (editor_data.c push_json), as the test makes it by hand.
    local null_rule = setmetatable({with = {"kuriboh", 4}, result = false}, {__null = {result = true}})
    local q = fused({fusions = {{with = {2, 1}, result = 5}, null_rule}})
    local changed = row_of(q, 1, 2)
    assert(changed and changed.result == 5 and changed.mod, "the mod's rule takes the disc's pair, either order")
    assert(q:fusion_changed(1, 2), "and the row says so")
    local forbidden = row_of(q, 2, 4)
    assert(forbidden and forbidden.result == nil and forbidden.mod, "a forbidden fusion is a row of its own")
    assert(q:fusion_changed(2, 4), "and a change")

    -- Save writes only what differs from the disc, and not a rule the file already says: both
    -- rules are the file's own (1+2 is 5, 2+4 is forbidden), so neither is written again.
    local rules = q:fusion_edits()
    assert(#rules == 0, "nothing to write: the file says both rules already")

    -- A null result in the file is the forbid the game reads (tables.c read_fusion: no "result"
    -- at all is a rule it drops, a null one is the forbid). Read as one, it is not written again.
    local qn = fused({fusions = {setmetatable({with = {1, 2}, result = false}, {__null = {result = true}})}})
    local forbidden_disc = row_of(qn, 1, 2)
    assert(forbidden_disc and forbidden_disc.result == nil and forbidden_disc.mod,
           "a null result forbids the disc's pair")
    assert(#qn:fusion_edits() == 0, "and the file's own forbid is not written again")

    -- A remove of a result the disc makes, the file's own and nobody's edit: the rows are gone, and
    -- nothing is written (Save writes only what the screen edited).
    local r = fused({fusions = {{remove = 5}}})
    assert(#r:fusion_rows() == 1 and row_of(r, 1, 2), "the disc's pairs that make 5 are gone")
    assert(#r:fusion_edits() == 0, "and the file's own remove is not written again")
    -- A remove of all, as the file has it, is not shown: the rows are the mod's and the disc's off.
    local all = fused({fusions = {{remove = "all"}}})
    assert(#all:fusion_rows() == 0 and #all:fusion_edits() == 0, "a remove of all is the file's, not written again")

    -- A rule the editor cannot read stays in the file: it is not shown, and not written again.
    local s = fused({fusions = {{with = {1, 2}, result = 99}, {with = {1}, result = 2}, "text"}})
    assert(row_of(s, 1, 2).result == 3, "a rule naming a card the disc lacks is not shown")
    assert(#s:fusion_edits() == 0, "and nothing is written for a file the editor did not change")

    -- A mod's new pair, added through the screen: it is written.
    s:set_fusion(1, 4, 5)
    assert(s:fusion_changed(1, 4), "a new pair is a change")
    local edits = s:fusion_edits()
    assert(#edits == 1 and edits[1].with[1] == 1 and edits[1].with[2] == 4 and edits[1].result == 5, "written")

    -- Save hands them to write(), and they are then the file's.
    local writes = {}
    s:save(function(folder, name, cards, drops, fusions)
        writes[#writes + 1] = {folder, name, cards, drops, fusions}
        return true
    end)
    assert(writes[1][5] and writes[1][5][1].with[2] == 4, "the fusions go with the cards")
    assert(not s:unsaved(), "after a save nothing is unsaved")
    assert(#s:fusion_edits() == 0, "and nothing is written again")

    -- A remove only takes the disc's answer away: a with rule of the mod's before it still
    -- fuses (tables.c read_fusion logs the removal, and Tables_Fusion is asked first).
    local u = fused({fusions = {{with = {1, 2}, result = 5}, {remove = 5}}})
    local kept = row_of(u, 1, 2)
    assert(kept and kept.result == 5 and kept.mod, "A + B still fuses under a remove of its result")
    assert(row_of(u, 2, 4) == nil, "the disc's other recipes of 5 are gone")
    for _, rule in ipairs(u:fusion_edits()) do
        assert(not (rule.with and rule.with[1] == 1 and rule.result == nil), "Save does not rewrite A + B as null")
    end

    -- Two results whose every recipe a remove takes away, the file's own and nobody's edit: the
    -- rows are gone, and nothing is written.
    local v = fused({fusions = {{remove = 3}, {remove = 5}}})
    assert(#v:fusion_rows() == 0, "every disc pair is gone")
    assert(#v:fusion_edits() == 0, "and neither of the file's removes is written again")

    -- Taking a pair back to the disc's is no change.
    s:set_fusion(1, 4, nil)
    assert(not s:fusion_changed(1, 4) and row_of(s, 1, 4) == nil, "as on the disc again")

    -- A rule with no "result" member is one the game drops (tables.c read_fusion notes it and
    -- returns): the disc's answer stands, and the rule is kept in the file as it is, not
    -- rewritten as a forbid.
    local n = fused({fusions = {{with = {1, 2}}}})
    local disc_pair = row_of(n, 1, 2)
    assert(disc_pair and disc_pair.result == 3 and not disc_pair.mod, "a with rule with no result changes nothing")
    assert(#n:fusion_edits() == 0, "and Save writes nothing for it")

    -- A result the editor cannot name (a mod's card, by name) is a rule it does not show, but the game
    -- reads it: the file's answer for the pair is not the older rule the editor did read, so the
    -- screen's own is written rather than taken for the same.
    local unread = fused({fusions = {{with = {1, 2}, result = 5}, {with = {1, 2}, result = "Other Mod Card"}}})
    unread:set_fusion(1, 2, 5)
    local unread_edits = unread:fusion_edits()
    assert(#unread_edits == 1 and unread_edits[1].result == 5,
           "the file's last rule names a card the editor cannot, so the 5 is written: " .. #unread_edits)
    -- But the pair's answer is its LAST rule, in the file's order: a readable rule after the unreadable
    -- one is the game's answer, and nothing is written for it.
    local back = fused({fusions = {{with = {1, 2}, result = "Other Mod Card"}, {with = {1, 2}, result = 5}}})
    back:set_fusion(1, 2, 5)
    assert(#back:fusion_edits() == 0, "an unreadable rule, then a readable 5: nothing to write: " .. #back:fusion_edits())
    local back_writes = 0
    assert(back:save(function() back_writes = back_writes + 1 return true end) == true, "the save writes")
    assert(not back:unsaved(), "and nothing is left unsaved")
    assert(#back:fusion_edits() == 0, "nor written again")

    -- A "result": false is a JSON boolean, not a null: the game's card() fails on it, so read_fusion
    -- drops the rule (tables.c: "result" is a card, or null to forbid), and the disc's answer stands.
    local boolean = fused({fusions = {{with = {1, 2}, result = false}}})
    local boolean_pair = row_of(boolean, 1, 2)
    assert(boolean_pair and boolean_pair.result == 3 and not boolean_pair.mod,
           "a false result is a rule the game drops: the disc's pair")
    assert(#boolean:fusion_edits() == 0, "and nothing is written for it")

    -- The last rule of a pair is the one the game reads (tables.c read_fusion, rules in order): the
    -- file makes 1+2 = 5 and then forbids it (a null). The screen at 5 is what the game has, so nothing
    -- is written; a reader that stopped at the first rule (5) would skip it and leave the forbid.
    local null_result = setmetatable({with = {1, 2}, result = false}, {__null = {result = true}})
    local last = fused({fusions = {{with = {1, 2}, result = 5}, null_result}})
    last:set_fusion(1, 2, 5)
    assert(row_of(last, 1, 2).result == 5, "the file's last rule for the pair forbids it; the screen makes it 5")
    local last_edits = last:fusion_edits()
    assert(#last_edits == 1 and last_edits[1].with[1] == 1 and last_edits[1].with[2] == 2 and last_edits[1].result == 5,
           "the screen at 5 over the file's forbid: the 5 is written, once")

    -- A pair's key is its two card ids: with card mods (ids past 1023), (1, 1030) and (2, 6) are two pairs, not
    -- one (they would share 1 * 1024 + 1030 = 2 * 1024 + 6).
    local many = {count = 1100, disc = function(id) return {name = "Card " .. id} end,
                  fusions = function() return {{1, 1030, 7}, {2, 6, 8}} end}
    local big = Project.new(many, Names, "mods/x", "x")
    assert(#big:fusion_rows() == 2, "two pairs of a card mod's ids are two rows: " .. #big:fusion_rows())
    assert(big:disc_result(1, 1030) == 7 and big:disc_result(2, 6) == 8, "each keeps its own result")

    -- A pair with one of the mod's own cards, moved from no rule to never to a result and back:
    -- what the screen shows is written once, and nothing after the Save.
    local had = Project.Added
    Project.Added = dofile((project_path:gsub("project%.lua$", "")) .. "added_cards.lua")
    local function rule(state)
        if state == "none" then return nil end
        if state == "never" then return setmetatable({with = {2, "x:ding:1"}, result = false}, {__null = {result = true}}) end
        return {with = {2, "x:ding:1"}, result = state}
    end
    local function set(p, own, state) p:set_fusion(2, own, state == "none" and "disc" or state ~= "never" and state or nil) end
    local function shown(p, own)
        local r = p:fusion_of(2, own)
        return not r and "none" or r.result or "never"
    end
    -- What a move writes: nothing, a drop, a never (a null) or the result.
    local function written(p)
        local e = p:fusion_edits()
        return #e == 0 and "-" or (e[1].drop and "drop" or e[1].result or "null")
    end
    local function wanted(from, to)
        return from == to and "-" or to == "none" and "drop" or to == "never" and "null" or to
    end
    for _, from in ipairs({"none", "never", 4, 5}) do
        for _, to in ipairs({"none", "never", 4, 5}) do
            local p = fused({id = "x", cards = {{copy = 1, id = "ding", name = "Ding"}}, fusions = {rule(from)}})
            local own = p:added_cards()[1].id
            local where = "file " .. from .. " -> screen " .. to
            assert(shown(p, own) == from, where .. ": the file's state is shown: " .. shown(p, own))
            assert(#p:fusion_edits() == 0, where .. ": nothing to write when opened")
            set(p, own, to)
            assert(written(p) == wanted(from, to), where .. ": written " .. written(p))
            p:save(function() return true end)
            assert(shown(p, own) == to, where .. ": the screen after Save: " .. shown(p, own))
            assert(#p:fusion_edits() == 0, where .. ": nothing left after Save")
            for _, next_ in ipairs({"none", "never", 4}) do
                set(p, own, next_)
                assert(written(p) == wanted(to, next_), where .. ", then " .. next_ .. ": written " .. written(p))
            end
        end
    end
    Project.Added = had
end

-- --- rituals --------------------------------------------------------------
--
-- The disc's table is the reader's list, records {ritual, t1, t2, t3, result}, each card named by
-- yfm.cards.disc. The mod's "rituals" is the game's own list of entries (notes/gameplay-tables.md):
-- the latest entry of a ritual card is the one used, as the game reads them from the end.

-- The disc's rituals of this test's cards: 4 takes 1, 2, 3 and makes 5; 3 takes 2, 4, 1 and
-- makes 2; and 4 again, which the first record wins for the disc's table.
local DISC_RITUALS = {{4, 1, 2, 3, 5}, {3, 2, 4, 1, 2}, {4, 1, 2, 3, 1}}
local function disc_rituals(limit)
    local out = {}
    for i = 1, math.min(#DISC_RITUALS, limit or #DISC_RITUALS) do out[i] = DISC_RITUALS[i] end
    return out
end

local function ritualed(manifest, bases)
    -- The game's ritual table lookup is the disc's, first record of a ritual: a record of
    -- RITUALS_DISC's cards only. The Rituals tests' own disc types cards 3, 4 and 5 as Ritual cards
    -- (tables.c read_rituals keeps no entry of any other), leaving the shared CARDS as the Equips
    -- tests read them. `bases` gives a card's base id (cards.c Cards_BaseId).
    local ritual_types = {[3] = 22, [4] = 22, [5] = 22}
    local function disc(id)
        local card = game.disc(id)
        if card and ritual_types[id] then card.type = ritual_types[id] end
        if card and bases and bases[id] then card.base = bases[id] end
        return card
    end
    local cards_with_rituals = {count = game.count, disc = disc, rituals = disc_rituals}
    local p = Project.new(cards_with_rituals, Names, "mods/x", "x", manifest)
    return p
end

-- The repros of tmp/agy_review2.md's defects 1 and 4: after Save, everything the Rituals tab shows
-- of a ritual -- its rows, its notes and the warnings of the entries the game leaves out -- is what
-- a freshly opened project shows, nothing is unsaved, and a second Save writes the same list.
-- `do_it` is what the player did through the screen.
-- The mod's file after Save: its "rituals" less the own entries the rules replaced (own_at), then
-- the rules' entries as the C writer writes them (editor_data.c collect_rituals).
local function saved_manifest(manifest, rules)
    local items, out, replaced = manifest.rituals or {}, {}, {}
    for _, rule in ipairs(rules or {}) do
        if rule.own_at and rule.own_at > 0 then replaced[rule.own_at] = true end
    end
    for i, entry in ipairs(items) do if not replaced[i] then out[#out + 1] = entry end end
    for _, rule in ipairs(rules or {}) do
        -- A rule with no body takes its own entry away and writes nothing in its place
        -- (mod_project.c skips an empty body).
        if rule.removed or rule.result ~= nil then
            local entry = {card = rule.card, setting = rule.setting, value = rule.value}
            if rule.removed then
                entry.result = false
                setmetatable(entry, {__null = {result = true}})
            else
                entry.result = rule.result
                if rule.tributes then entry.tributes = rule.tributes end
                entry.tributes_from = rule.tributes_from
            end
            out[#out + 1] = entry
        end
    end
    local copy = {}
    for key, value in pairs(manifest) do copy[key] = value end
    -- Save writes the member it wrote rules into, even when the file had none.
    copy.rituals = out
    return copy
end

local function saved_as_reopened(manifest, do_it, what)
    local p = ritualed(manifest)
    do_it(p)
    -- What the tab shows of each row before Save: the row, its note, its warnings.
    local function shown(who)
        local out = {}
        for _, row in ipairs(who:ritual_rows()) do
            local ritual = row.ritual
            out[#out + 1] = table.concat({tostring(ritual), tostring(row.result), tostring(row.removed),
                tostring(row.mod), tostring(row.gated), tostring(#(row.tributes or {})),
                tostring(who:ritual_note(ritual))}, " | ")
        end
        -- The warnings of the entries the game leaves out, for every ritual of the table.
        for _, row in ipairs(who:ritual_rows()) do
            local notes = who:ritual_notes(row.ritual)
            if #notes > 0 then out[#out + 1] = row.ritual .. ": " .. table.concat(notes, "; ") end
        end
        return out
    end
    local before = shown(p)
    local function compare(a, b, why)
        assert(#a == #b, what .. ": " .. why .. ": " .. #a .. " rows, not " .. #b)
        for i = 1, #a do assert(a[i] == b[i], what .. ": " .. why .. ", row " .. i .. ": " .. a[i] .. "  ~  " .. b[i]) end
    end
    local first = {}
    assert(p:save(function(folder, name, cards, drops, fusions, equips, rituals)
        first = rituals
        return true
    end), what .. ": the save writes")
    assert(not p:unsaved(), what .. ": nothing is unsaved after Save")
    local reopened = ritualed(saved_manifest(manifest, first))

    compare(before, shown(reopened), "the screen before Save and a freshly opened project")
    compare(shown(p), shown(reopened), "the screen after Save and a freshly opened project")
    -- A second Save writes the same list: the first list is the file's now, so nothing (a
    -- duplicate of it would be a second entry the game reads over the first -- the defect).
    local second = {}
    assert(p:save(function(folder, name, cards, drops, fusions, equips, rituals) second = rituals return true end),
           what .. ": the second save writes")
    assert(#second == 0, what .. ": the second Save writes nothing: " .. #second)
    assert(#reopened:ritual_edits() == 0, what .. ": and a reopened one has nothing to write: " ..
           #reopened:ritual_edits())
    return first, p
end

local function ritual_merge_tests()
    -- F3: an entry of a card named later by a string ("4", the card's name) is not the editor's
    -- own: the game keys a rule by the card number it resolves to (tables.c read_rituals) as
    -- last_at does now, so the hand-written later entry wins for the card.
    local mixed = ritualed({rituals = {{card = 4, tributes = {1}, result = 3}, {card = "4", tributes = {2}, result = 3},
                                    {card = "Dark Hole", tributes = {3}, result = 3}}})
    local own = {}
    for i, read in ipairs(mixed.ritual_file) do if read.own then own[#own + 1] = i end end
    assert(#own == 0, "no entry is the editor's own: a later entry of the card is: " .. table.concat(own, ","))
end

local function ritual_effect_tests()
    -- F1: a card's mod "effect" is kept in one store (card_effects), a change of the card that "As on the disc" takes away.
    local inherited = ritualed({cards = {{replace = 5, effect = 4}}})
    assert(inherited:ritual_of(5) and inherited:ritual_of(5).result == 5, "5 plays by 4's recipe")
    assert(inherited:is_changed(5) and not inherited:unsaved(), "which is the mod's change of it")
    inherited:reset(5)
    assert(inherited:effect_of(5) == 5 and not inherited:is_changed(5) and inherited:unsaved(), "as on the disc it plays as itself")
    assert(next(inherited:fields(5)) == nil, "and nothing is written of it")
    assert(not same(inherited:ritual_of(5), ritualed({cards = {{replace = 5, effect = 4}}}):ritual_of(5)), "nor is the ritual 4's")
    -- F4: a card playing by another card's ritual (its mod "effect") is LOCKED: the game's answer
    -- is the other card's, which this tab cannot show or write safely. The note says why, and Save
    -- writes nothing for it.
    local redirected = ritualed({cards = {{replace = 5, type = "Ritual", effect = 4}},
                                 rituals = {{card = 4, tributes = {1, 2}, result = 3}}})
    local row5 = redirected:ritual_of(5)
    assert(row5 and row5.locked, "5 plays by 4's ritual: it is locked")
    assert(redirected:ritual_note(5) == "Plays by another card's ritual (effect): edit it in mod.json",
           "and the note says why: " .. tostring(redirected:ritual_note(5)))
    redirected:set_ritual(5, {1}, nil, 2)
    assert(#redirected:ritual_edits() == 0, "Save writes nothing for it: " .. #redirected:ritual_edits())
    -- 4 itself is not locked: it plays by its own effect.
    assert(not redirected:ritual_of(4).locked, "4 is not locked")
    -- A copy: card 3's base is 4 (cards.c Cards_BaseId), so it plays by 4's ritual, with no mod
    -- "effect" entry of its own. Every row is locked by ritual_lock, whatever makes it: the row
    -- shows the lock and its note, and set_ritual refuses it.
    local copied = ritualed({}, {[3] = 4})
    assert(copied:effect_of(3) == 4, "3 plays by 4: " .. copied:effect_of(3))
    local row3 = copied:ritual_of(3)
    assert(row3 and row3.locked == "effect", "the copy's row is locked: " .. tostring(row3 and row3.locked))
    assert(copied:ritual_note(3) == "Plays by another card's ritual (effect): edit it in mod.json",
           "with the note: " .. tostring(copied:ritual_note(3)))
    assert(copied:set_ritual(3, {1}, nil, 2) == false, "and it takes no edit")
    assert(#copied.ritual_screen == 0, "nothing is recorded")
    -- F5: an entry of a result the editor cannot read (a mod card) is kept in the file and the
    -- game may read it: it is kept as the file has it, not silently missing from the file's reading.
    local unread = ritualed({rituals = {{card = 4, tributes = {1}, result = "other_mod:card:1"}}})
    assert(#unread.ritual_file == 1 and unread.ritual_file[1].unread, "the entry is read, kept (unread): " .. #unread.ritual_file)
    -- F2: effect_of mirrors cards.c Cards_EffectId -- the mod's effect, else the base card -- and is
    -- never -1: a card whose type text nothing knows still plays by its base.
    local unknown = ritualed({cards = {{replace = 5, type = "Nope"}}})
    assert(unknown:effect_of(5) == 5, "an unknown type text leaves the effect the card itself: " .. unknown:effect_of(5))
end
local function ritual_unread_tests()
    -- F5: the game's answer of a card may be an entry this editor cannot read (its result or a tribute
    -- names a card of another mod, tables.c Cards_Reference): the card is LOCKED -- the tab shows why,
    -- its buttons are off, and Save writes (or takes away) nothing of it. Over-locking is safe.
    local note = "An entry names a card this editor does not know: edit it in mod.json"
    local unread = {card = 4, tributes = {1}, result = "other_mod:card:1"}
    local p = ritualed({rituals = {unread}})
    assert(p:ritual_of(4) and p:ritual_of(4).locked, "an unreadable result locks the card")
    assert(p:ritual_note(4) == note, "and the note says why: " .. tostring(p:ritual_note(4)))
    -- Any edit is written for nothing: nothing new, and nothing taken away.
    p:set_ritual(4, {1, 2, 3}, nil, 5)
    assert(#p:ritual_edits() == 0, "Save writes nothing for a locked card: " .. #p:ritual_edits())
    assert(p:save(function() return true end), "the save writes")
    assert(#p.ritual_file == 1 and p.ritual_file[1].unread, "the file's entry stays, as it is: " .. #p.ritual_file)
    -- An old own entry of the card stays too: nothing of a locked card is removed (it is the last
    -- entry, the unread one before it).
    local own = ritualed({rituals = {unread, {card = 4, tributes = {2}, result = 3}}})
    assert(own:written_ritual(4) == 2, "the editor's own entry is the second: " .. tostring(own:written_ritual(4)))
    own:set_ritual(4, nil, nil, "disc")
    assert(#own:ritual_edits() == 0, "As on the disc writes nothing either: " .. #own:ritual_edits())
    -- A tribute the editor cannot name locks it too (a plain id, a string, a requirement object's card).
    for _, tribute in ipairs({"other_mod:card:1", {card = "other_mod:card:1"}}) do
        local t = ritualed({rituals = {{card = 4, tributes = {tribute}, result = 3}}})
        assert(t:ritual_of(4) and t:ritual_of(4).locked, "an unreadable tribute locks the card: " .. tostring(tribute))
        assert(t:ritual_note(4) == note, "with the note")
    end
    -- A gated entry is read too: its card is locked whatever the setting.
    local gated = ritualed({settings = {{key = "hard_only", type = "bool"}},
                            rituals = {{card = 4, tributes = {1}, result = "other_mod:card:1", setting = "hard_only"}}})
    assert(gated:ritual_of(4) and gated:ritual_of(4).locked, "a gated entry naming a card locks it too")
end

local function ritual_retype_tests()
    -- F7: a pending ritual change of a card retyped away from Ritual is kept (equip_saved keeps one
    -- too), and written when the type is given back.
    local p = ritualed()
    p:set_ritual(4, {1, 2}, nil, 3)
    p:set(4, "type", 3)
    assert(p:save(function() return true end), "the save writes")
    p:set(4, "type", 22)
    local edits = p:ritual_edits()
    assert(#edits == 1 and edits[1].card == 4 and edits[1].result == 3,
           "the edit is kept while the card is no ritual, and written once it is one again: " .. #edits)
end

local function ritual_tests()
    local p = ritualed()
    assert(#p:ritual_rows() == 2, "the disc's rituals, one row each")
    local row = p:ritual_of(4)
    assert(row and row.result == 5 and row.tributes[1] == 1 and not row.mod, "a disc row: its tributes and result")
    assert(p:ritual_of(4).result == 5, "the first record of a ritual is the disc's table's")

    -- An entry counts only when the card, as the mod makes it, is a Ritual card and the disc type of
    -- the card it plays by is a ritual's too (tables.c read_rituals). Cards 3, 4 and 5 are Rituals
    -- on this disc; card 1 is a Dragon, and card 2 a Beast.
    local typed = ritualed({rituals = {{card = 5, tributes = {1}, result = 2},
                                       {card = 1, tributes = {5}, result = 5},
                                       {card = 2, tributes = {5}, result = 5}}})
    assert(typed:ritual_of(5) and typed:ritual_of(5).result == 2,
           "a Ritual card's entry counts: notes " .. table.concat(typed:ritual_notes(5), "; ") .. " rows " .. #typed:ritual_rows())
    assert(#typed:ritual_notes(1) == 1, "a Dragon's entry is dropped, with why: " .. #typed:ritual_notes(1))
    assert(typed:ritual_notes(1)[1]:find("ritual"), "the why says it: " .. tostring(typed:ritual_notes(1)[1]))
    assert(#typed:ritual_notes(2) == 1, "a Beast's entry is dropped too")
    -- A card the mod types Ritual, whose effect (its own card, when it names none) is no ritual: the
    -- game drops its entry, as it does for any card only typed Ritual.
    local made = ritualed({cards = {{replace = 1, type = "Ritual"}},
                           rituals = {{card = 1, tributes = {2, 3}, result = 5}}})
    assert(#made:ritual_notes(1) == 1, "a card the mod makes a Ritual, but whose effect is a Dragon: dropped: " ..
           #made:ritual_notes(1))
    local made_effect = ritualed({cards = {{replace = 1, type = "Ritual", effect = 4}},
                                  rituals = {{card = 1, tributes = {2, 3}, result = 5}}})
    assert(made_effect:ritual_of(1) and #made_effect:ritual_notes(1) == 0,
           "a card the mod makes a Ritual whose effect is 4's: its entry counts")
    local no_effect = ritualed({cards = {{replace = 5, type = "Ritual", effect = 1}},
                                rituals = {{card = 5, tributes = {1}, result = 2}}})
    assert(#no_effect:ritual_notes(5) == 1, "a Ritual whose effect is a Dragon: dropped: " .. #no_effect:ritual_notes(5))
    -- A card that is a ritual through its "effect" only, with no entry of its own, shows the effect's
    -- recipe; "As on the disc" on it gives that recipe.
    local copy = ritualed({cards = {{replace = 1, type = "Ritual", effect = 4}}})
    assert(copy:ritual_of(1) and copy:ritual_of(1).result == 5 and copy:ritual_of(1).tributes[1] == 1,
           "a card playing by 4's ritual shows 4's recipe: " .. tostring(copy:ritual_of(1) and copy:ritual_of(1).result))
    copy:set_ritual(1, {1, 2, 3}, nil, 5) -- 4's recipe, written as 1's own entry
    assert(copy:save(function() return true end), "the save writes")
    copy:set_ritual(1, nil, nil, "disc")
    local back_effect = copy:ritual_edits()
    assert(#back_effect == 0, "as on the disc: it is 4's recipe again, nothing more to write: " .. #back_effect)
    -- A card changed on the Cards tab changes what the Rituals tab shows (the caches are cleared).
    local live = ritualed({cards = {{replace = 1, effect = 4}}})
    assert(live:ritual_of(1) == nil, "card 1 is no ritual yet: no row")
    live:set(1, "type", 22)
    assert(live:ritual_of(1) and live:ritual_of(1).result == 5,
           "made a Ritual playing by 4's: its row shows 4's recipe: " .. tostring(live:ritual_of(1) and live:ritual_of(1).result))
    -- 5A: the "effect" given as a card's name is the card's number (cards.c Cards_Reference).
    local by_name = ritualed({cards = {{replace = 1, type = "Ritual", effect = "Tiny"}},
                              rituals = {{card = 1, tributes = {2, 3}, result = 5}}})
    assert(by_name:ritual_of(1) and #by_name:ritual_notes(1) == 0,
           "an effect by name counts: " .. tostring(by_name:ritual_of(1) and by_name:ritual_of(1).result) ..
           " " .. table.concat(by_name:ritual_notes(1), "; "))
    -- 5B: the type changed on the Cards tab is read again for the file's entries.
    local retyped = ritualed({rituals = {{card = 5, tributes = {1}, result = 2}}})
    assert(retyped:ritual_of(5) and #retyped:ritual_notes(5) == 0, "card 5 is a Ritual: its entry counts")
    retyped:set(5, "type", 3)
    assert(#retyped:ritual_notes(5) == 1, "typed a Warrior: its entry is dropped, as a reopened mod drops it: " ..
           #retyped:ritual_notes(5))
    retyped:set(5, "type", 22)
    assert(#retyped:ritual_notes(5) == 0, "typed a Ritual again: it counts again")

    -- The mod's entry over the disc's: the latest one is the one used.
    local q = ritualed({rituals = {{card = 4, tributes = {1, 2, 5}, result = 3},
                                   {card = 4, tributes = {2, 3}, result = 1}}})
    assert(q:ritual_of(4).result == 1 and #q:ritual_of(4).tributes == 2, "the latest entry of a ritual wins")
    assert(q:ritual_changed(4), "and the row says so")
    -- A gated entry (a rule under a mod setting) applies only while the setting has its value
    -- (mods.c Mods_EntryUsed, entry_used): the row shows the ungated answer, with a note naming the
    -- setting when a gated entry comes after it. A gate is a "setting" the mod declares in its own
    -- mod.json, with no "value" or a number one.
    local function gated(rituals)
        return ritualed({settings = {{key = "hard_only", type = "bool"}}, rituals = rituals})
    end
    local gated_after = gated({{card = 4, tributes = {2}, result = 5},
                               {card = 3, tributes = {1}, result = 1, setting = "hard_only", value = 1},
                               {card = 4, tributes = {2}, result = 1}})
    assert(gated_after:ritual_of(3).result == 2,
           "the ungated answer is shown: " .. tostring(gated_after:ritual_of(3).result))
    assert(gated_after:ritual_note(3) == "Another rule takes over while hard_only is set",
           "and the gated entry after it is noted: " .. tostring(gated_after:ritual_note(3)))
    -- A gated entry before the ungated answer is no note: the later entry wins anyway.
    local gated_before = gated({{card = 3, tributes = {1}, result = 1, setting = "hard_only"},
                                {card = 3, tributes = {2}, result = 4}})
    assert(gated_before:ritual_of(3).result == 4 and gated_before:ritual_note(3) == nil,
           "a gated entry before it is no note: " .. tostring(gated_before:ritual_note(3)))
    -- A card with only a gated entry, and no disc ritual, still gets a row: the disc's recipe of a card
    -- the disc has as a ritual, or none -- with the note.
    local gated_only = gated({{card = 5, tributes = {1}, result = 2, setting = "hard_only"}})
    assert(gated_only:ritual_of(5) ~= nil, "a row for a card with only a gated entry")
    assert(gated_only:ritual_of(5).result == nil and not gated_only:ritual_of(5).mod,
           "with no answer of its own: " .. tostring(gated_only:ritual_of(5).result))
    assert(gated_only:ritual_note(5) == "Another rule takes over while hard_only is set",
           "and the note: " .. tostring(gated_only:ritual_note(5)))
    -- Not a gate, and the game warns of it and uses the entry (mods.c entry_used): a "setting" the mod
    -- does not declare, and a "value" that is not a number (a true).
    local undeclared = ritualed({rituals = {{card = 5, tributes = {1}, result = 2, setting = "hard_only", value = 1}}})
    assert(undeclared:ritual_of(5).result == 2 and undeclared:ritual_note(5) == nil,
           "a setting the mod does not declare: the entry is used: " .. tostring(undeclared:ritual_of(5).result) ..
           " " .. tostring(undeclared:ritual_note(5)))
    local true_value = gated({{card = 5, tributes = {1}, result = 2, setting = "hard_only", value = true}})
    assert(true_value:ritual_of(5).result == 2 and true_value:ritual_note(5) == nil,
           "a value that is not a number: the entry is used: " .. tostring(true_value:ritual_of(5).result) ..
           " " .. tostring(true_value:ritual_note(5)))
    -- An empty "setting" is no gate either: the game warns and uses the entry.
    local empty = gated({{card = 5, tributes = {1}, result = 2, setting = ""}})
    assert(empty:ritual_of(5).result == 2 and empty:ritual_note(5) == nil,
           "an empty setting: the entry is used: " .. tostring(empty:ritual_of(5).result))

    -- A result of null takes the ritual away: a null reaches Lua as false, and the entry's metatable
    -- keeps its name (editor_data.c push_json). A JSON false is not a null: the game drops the entry.
    local nulled = setmetatable({card = 3, tributes = {1, 2, 3}, result = false}, {__null = {result = true}})
    local r = ritualed({rituals = {nulled}})
    assert(r:ritual_of(3).removed, "a ritual taken away is shown as removed")
    assert(#r:ritual_edits() == 0, "and the file's entry is not written again")
    -- With a null result the game reads no tributes: one the editor cannot read (a mod's card, six
    -- of them, a bad tributes_from) is still a take-out, and Take out again writes nothing.
    local odd = setmetatable({card = 3, tributes = {"my-mod:card:1", 1, 2, 3, 4, 5}, tributes_from = "deck",
                              result = false}, {__null = {result = true}})
    local o = ritualed({rituals = {odd}})
    assert(o:ritual_of(3).removed and #o:ritual_of(3).tributes == 0, "a null result is a take-out whatever tributes it has")
    o:set_ritual(3, nil, nil, nil)
    assert(#o:ritual_edits() == 0, "a second Take out writes nothing: " .. #o:ritual_edits())
    -- And an own take-out with anything beside the null is not the editor's own (it is hand-written).
    local beside = setmetatable({card = 3, tributes = {1}, result = false}, {__null = {result = true}})
    local b = ritualed({rituals = {beside}})
    assert(not (b.ritual_file[1] and b.ritual_file[1].own), "a take-out with tributes beside it is not the own entry")
    local falsed = ritualed({rituals = {{card = 3, tributes = {1, 2, 3}, result = false}}})
    assert(not falsed:ritual_of(3).removed and falsed:ritual_of(3).result == 2,
           "a false result is dropped by the game: the disc's recipe is shown")
    assert(#falsed:ritual_notes(3) == 1, "and why is noted")
    -- Save keeps the dropped entry, and the notes are the saved file's: not the old file's, which is
    -- gone (a warning of an entry that is not there any more would stay until the mod is opened again).
    local saved_writes = {}
    assert(falsed:save(function(folder, name, cards, drops, fusions, equips, rituals)
        saved_writes = rituals
        return true
    end), "the save writes")
    assert(#saved_writes == 0, "nothing of the dropped entry is written: " .. #saved_writes)
    assert(#falsed:ritual_notes(3) == 1, "the kept entry is still noted: " .. #falsed:ritual_notes(3))
    local reopened = ritualed({rituals = {{card = 3, tributes = {1, 2, 3}, result = false}}})
    assert(#reopened:ritual_notes(3) == 1, "and a re-opened mod notes it too")
    -- The kept dropped entry is still noted after Save, as a re-opened mod notes it: Save keeps
    -- the entry in the file (the own entry written for the card does not take its warning away).
    local taken = ritualed({rituals = {{card = 3, tributes = {1, 2, 3}, result = false}}})
    assert(#taken:ritual_notes(3) == 1, "the dropped entry is noted")
    taken:set_ritual(3, {1, 2, 3}, nil, 6)
    assert(taken:save(function() return true end), "the save writes")
    assert(#taken:ritual_notes(3) == 1, "the kept entry is still noted after Save: " .. #taken:ritual_notes(3))
    local taken_again = ritualed({rituals = {{card = 3, tributes = {1, 2, 3}, result = false}}})
    assert(#taken_again:ritual_notes(3) == 1, "as a re-opened mod notes it")
    -- A ritual card whose entry names a card the editor cannot resolve is locked: its row says why,
    -- its buttons are off, and nothing of it is written. Card 4's first entry names card 99.
    local s = ritualed({rituals = {{card = 4, tributes = {1, 2, 3}, result = 99},
                                   {card = 1, tributes = {1}, result = 2}, "text"}})
    assert(s:ritual_of(4).locked == "entry", "an entry naming a card the disc lacks locks the card")
    assert(#s:ritual_edits() == 0, "and nothing is written for a file the editor did not change")

    -- A change through the screen of an unlocked card is written, every key of it.
    local s2 = ritualed()
    s2:set_ritual(4, {2, {type = "Dragon"}}, "hand", 3)
    assert(s2:ritual_changed(4), "a changed ritual")
    local edits = s2:ritual_edits()
    assert(#edits == 1 and edits[1].card == 4 and edits[1].tributes[1] == 2 and edits[1].tributes[2].type == "Dragon"
           and edits[1].tributes_from == "hand" and edits[1].result == 3, "written with its tributes, from and result")

    -- Save hands them to write(), and they are then the file's.
    local writes = {}
    s2:save(function(folder, name, cards, drops, fusions, equips, rituals)
        writes[#writes + 1] = {folder, name, cards, drops, fusions, equips, rituals}
        return true
    end)
    assert(writes[1][7] and writes[1][7][1].card == 4, "the rituals go with the cards")
    assert(not s2:unsaved(), "after a save nothing is unsaved")
    assert(#s2:ritual_edits() == 0, "and nothing is written again")

    -- Back to the disc's: the own entry the Save wrote is not the file's any more (it said the
    -- screen's recipe, and the disc's is what the screen shows now): one write with no body takes it
    -- away, and after it nothing more is written.
    s2:set_ritual(4, nil, nil, "disc")
    local back = s2:ritual_edits()
    assert(not s2:ritual_changed(4), "as on the disc again")
    assert(#back == 1 and back[1].card == 4 and back[1].tributes == nil and back[1].result == nil,
           "the own entry goes: " .. #back .. " writes")
    local back_writes = {}
    s2:save(function(folder, name, cards, drops, fusions, equips, rituals)
        back_writes[#back_writes + 1] = rituals
        return true
    end)
    assert(#back_writes[1] == 1 and back_writes[1][1].tributes == nil, "one entry, with no body")
    assert(#s2:ritual_edits() == 0, "and nothing more is written")

    -- Taking a ritual away through the screen writes result null.
    local t = ritualed()
    t:set_ritual(4, nil, nil, nil)
    assert(#t:ritual_edits() == 1 and t:ritual_edits()[1].removed, "a removed ritual is written")
    assert(t:ritual_changed(4), "and the disc's ritual is shown as changed")

    -- The same edit made twice: one entry written, and the list Save wrote is not used up.
    local u = ritualed()
    u:set_ritual(4, {2, 3}, nil, 5)
    u:set_ritual(4, {2, 3}, nil, 5)
    local same_edits = u:ritual_edits()
    assert(#same_edits == 1, "the same edit twice is one entry")
    assert(#u:ritual_edits() == 1, "and the list stays for the next Save")
    local written = {}
    u:save(function(folder, name, cards, drops, fusions, equips, rituals)
        written = rituals
        return true
    end)
    assert(#written == 1, "one entry is handed to the writer")
    -- Save and open again: the written entry is the file's, so nothing is unsaved.
    local v = ritualed({rituals = written})
    assert(not v:unsaved(), "after Save and re-open nothing is unsaved")
    assert(#v:ritual_edits() == 0, "and ritual_edits is empty")

    -- A ritual the mod ADDED (the disc has none for the card), set back to the disc's: no entry of the
    -- file answers the card any more, so the row goes (not a phantom one of the disc's recipe).
    -- Card 5 is no ritual on this test's disc (4 and 3 are).
    local added = ritualed({rituals = {{card = 5, tributes = {1, 2}, result = 2}}})
    assert(added:ritual_of(5) and added:ritual_of(5).result == 2, "the mod's own ritual is listed")
    added:set_ritual(5, nil, nil, "disc")
    assert(added:ritual_of(5) == nil, "as on the disc: the row of a ritual the disc does not have goes")
    -- The file's entry is the card's last with only the editor's keys: the own entry, which Save removes --
    -- a rule with no body, not a take-out after it.
    local added_writes = {}
    added:save(function(folder, name, cards, drops, fusions, equips, rituals) added_writes = rituals return true end)
    assert(#added_writes == 1 and added_writes[1].card == 5 and added_writes[1].removed == nil and
           added_writes[1].tributes == nil, "the own entry is taken away: " .. #added_writes)
    assert(added:ritual_of(5) == nil, "after Save the row is still gone")

    -- But an older hand-written entry of the file still adds the ritual (a key the editor does not write
    -- makes it no own entry): Save keeps it, so the own entry is a take-out after it, and the row shows
    -- as removed.
    local older = ritualed({rituals = {{card = 5, tributes = {1, 2}, result = 2},
                                       {card = 5, tributes = {1}, result = 3, bonus = 1}}})
    assert(older:ritual_of(5).result == 3, "the last entry of the card is the one shown")
    older:set_ritual(5, nil, nil, "disc")
    local older_writes = older:ritual_edits()
    assert(#older_writes == 1 and older_writes[1].card == 5 and older_writes[1].removed,
           "an older entry still adds it: the own entry is a take-out: " .. #older_writes)
    assert(older:ritual_of(5) and older:ritual_of(5).removed, "and the row shows as removed")
    older:save(function() return true end)
    assert(older:ritual_of(5) and older:ritual_of(5).removed, "after Save it is still removed")
    -- Save and re-open: the take-out is the file's (a null result), and the row is still the removed one.
    local taken = setmetatable({card = 5, result = false}, {__null = {result = true}})
    local reopened = ritualed({rituals = {{card = 5, tributes = {1}, result = 3, bonus = 1}, taken}})
    assert(reopened:ritual_of(5) and reopened:ritual_of(5).removed, "re-opened: still removed")

    -- A gated entry is read as it is, but it is never the editor's own: it is a rule under a mod
    -- setting, and the screen's change is written after it, with no gate (else it would only apply
    -- while that setting is on).
    local g = ritualed({settings = {{key = "hard_only"}},
                        rituals = {{card = 4, tributes = {1, 2, 5}, result = 3, setting = "hard_only"}}})
    assert(g:ritual_of(4).result == 5 and not g:ritual_of(4).mod, "the gated entry is not the answer shown")
    assert(g:ritual_note(4) and g:ritual_note(4):find("hard_only"), "but it is noted: " .. tostring(g:ritual_note(4)))
    g:set_ritual(4, {1, 2, 5}, nil, 3)
    local gated = g:ritual_edits()
    assert(#gated == 1 and gated[1].setting == nil and gated[1].value == nil and gated[1].tributes[3] == 5,
           "the change is an own entry with no gate")
    assert(g:ritual_note(4) == nil, "and the own entry is the latest: no note")

    -- A requirement object is read as the game reads it (tables.c ritual_requirement): a value the
    -- game refuses drops its entry, which stays in the file with its warning, as a false result does.
    local function condition(tribute)
        return ritualed({rituals = {{card = 4, tributes = {tribute}, result = 3}}})
    end
    local ok_condition = condition({type = "Dragon", min_attack = 500, max_attack = 2500})
    assert(ok_condition:ritual_of(4).result == 3 and #ok_condition:ritual_notes(4) == 0,
           "a condition the game reads keeps its entry")
    local too_big = condition({min_attack = 10000})
    assert(too_big:ritual_of(4).result == 5, "a min_attack past the cards' is dropped: the disc's recipe is shown")
    assert(#too_big:ritual_notes(4) == 1 and too_big:ritual_notes(4)[1]:find("min_attack"),
           "and why is noted: " .. table.concat(too_big:ritual_notes(4), "; "))
    local inverted = condition({min_attack = 2000, max_attack = 1000})
    assert(#inverted:ritual_notes(4) == 1, "a minimum above its maximum is dropped")
    local bad_type = condition({type = "Ritual"})
    assert(#bad_type:ritual_notes(4) == 1, "a type no monster has is dropped")
    -- 6A: the game matches a type's letters only (cards.c Names_SameLetters), and knows the mod's own.
    local lower_type = condition({type = "dragon"})
    assert(#lower_type:ritual_notes(4) == 0 and lower_type:ritual_of(4).result == 3, "a type by its letters")
    local spaced_type = condition({type = "Winged-Beast"})
    assert(#spaced_type:ritual_notes(4) == 0 and spaced_type:ritual_of(4).result == 3,
           "punctuation and space are no part of a type's name")
    -- The game reads "card_types" as {"types": [{"id":, "name":}]} (cards.c), names only for monster
    -- type ids (0..19, 24..255).
    local own_type = ritualed({card_types = {types = {{id = 24, name = "Yokai"}}},
                               rituals = {{card = 4, tributes = {{type = "yokai"}}, result = 3}}})
    assert(#own_type:ritual_notes(4) == 0 and own_type:ritual_of(4).result == 3,
           "a monster type the mod declares: " .. table.concat(own_type:ritual_notes(4), "; "))
    local not_monster = ritualed({card_types = {types = {{id = 22, name = "Yokai"}}},
                                  rituals = {{card = 4, tributes = {{type = "yokai"}}, result = 3}}})
    assert(#not_monster:ritual_notes(4) == 1, "a declared name of a non-monster type id is no monster type")
    -- A type text the editor cannot resolve gives no type, not the disc's.
    local unresolved = ritualed({card_types = {types = {{id = 24, name = "Yokai"}}},
                                 cards = {{replace = 4, type = "Nope"}}})
    assert(unresolved:type_of(4) == -1, "an unresolved type text is no type: " .. tostring(unresolved:type_of(4)))
    assert(ritualed({card_types = {types = {{id = 24, name = "Yokai"}}}, cards = {{replace = 4, type = "Yokai"}}}):type_of(4) == 24, "a declared type text is its id, as cards.c type_choice reads it")
    assert(not unresolved:ritual_plays(4), "so the card plays no ritual")
    -- 6B: a number as Json_Number reads it (a string in decimal or hex, a boolean) is read, and it is
    -- never the own entry (the editor writes whole numbers only).
    local stringed = ritualed({rituals = {{card = 4, tributes = {{min_attack = "1500", max_level = "4"}}, result = 3}}})
    assert(#stringed:ritual_notes(4) == 0 and stringed:ritual_of(4).result == 3, "numbers in strings are read")
    assert(not (stringed.ritual_file[1] and stringed.ritual_file[1].own), "but the entry is not the own one")
    local hexed = ritualed({rituals = {{card = 4, tributes = {{min_attack = "0x10"}}, result = 3}}})
    assert(#hexed:ritual_notes(4) == 0, "a hex string is a number to Json_Number")
    local booleaned = ritualed({rituals = {{card = 4, tributes = {{min_attack = true}}, result = 3}}})
    assert(#booleaned:ritual_notes(4) == 0 and not (booleaned.ritual_file[1] and booleaned.ritual_file[1].own),
           "a boolean is 1 or 0 to Json_Number, and not the own entry")
    -- 6E: the count is checked before the tributes are read: six, one unreadable, is still "more than five".
    local six_entry = {card = 4, tributes = {{}, 1, 2, 3, 4, 5}, result = 3}
    local six = ritualed({rituals = {six_entry}})
    assert(#six:ritual_notes(4) == 1 and six:ritual_notes(4)[1]:find("more than five"),
           "six tributes are dropped for their count: " .. table.concat(six:ritual_notes(4), "; "))
    local bad_level = condition({min_level = 13})
    assert(#bad_level:ritual_notes(4) == 1, "a level past 12 is dropped")
    -- 4: a null in a numeric requirement field is dropped by the game, not 0.
    local num_null = setmetatable({min_attack = false}, {__null = {min_attack = true}})
    local dropped_null = condition(num_null)
    assert(#dropped_null:ritual_notes(4) == 1 and dropped_null:ritual_of(4).result == 5,
           "a null min_attack is dropped, the disc's recipe shown: " .. #dropped_null:ritual_notes(4))
    local bad_bool = condition({defense_gt_attack = 1})
    assert(#bad_bool:ritual_notes(4) == 1, "a defense_gt_attack that is not a boolean is dropped")
    local no_requirement = condition({})
    assert(#no_requirement:ritual_notes(4) == 1, "an empty requirement is dropped")
    -- A key the game does not know is left out of the requirement, the rest of it read: the entry stays.
    local unknown_key = condition({type = "Dragon", color = 1})
    assert(#unknown_key:ritual_notes(4) == 0 and unknown_key:ritual_of(4).result == 3,
           "an unknown key is left out, not the whole entry")

    -- "tributes_from": "field" is the disc's default (tables.c read_rituals: from = FIELD unless
    -- written): an entry saying it is the disc's answer, so it goes when the recipe is the disc's.
    local fielded = ritualed({rituals = {{card = 4, tributes = {1, 2, 3}, tributes_from = "field", result = 5}}})
    assert(fielded:ritual_of(4).result == 5, "the same recipe as the disc's, from the field")
    assert(#fielded:ritual_edits() == 0, "is no change to write: " .. #fielded:ritual_edits())
    assert(not fielded:ritual_changed(4), "and is not shown as changed")
    local handled = ritualed({rituals = {{card = 4, tributes = {1, 2, 3}, tributes_from = "hand", result = 5}}})
    assert(handled:ritual_changed(4) and #handled:ritual_edits() == 0,
           "a hand recipe is a change shown, and it is the file's already")

    -- An incomplete recipe (a tribute but no result yet, or a result but no tribute) is the screen's
    -- change, but Save writes no entry for it: the game needs both. It stays unsaved, and a Save of
    -- nothing else leaves it on the screen. Completing it writes one entry the game reads.
    local half = ritualed()
    half:set_ritual(4, {2, 3}, nil, nil)
    assert(#half:ritual_edits() == 0, "nothing is written while it has no result: " .. #half:ritual_edits())
    assert(half:ritual_incomplete() and half:unsaved(), "but it is a change, unsaved")
    half:save(function() return true end)
    assert(half:ritual_incomplete() and half:unsaved(), "a Save writes nothing of it, and it stays")
    local no_tributes = ritualed()
    no_tributes:set_ritual(4, nil, nil, 5)
    assert(#no_tributes:ritual_edits() == 0 and no_tributes:unsaved(),
           "a result with no tribute is not written either, and is unsaved")
    half:set_ritual(4, {2, 3}, nil, 5)
    local complete = half:ritual_edits()
    assert(#complete == 1 and complete[1].card == 4 and complete[1].tributes[1] == 2 and complete[1].result == 5,
           "both there: one entry, with the tribute and the result")
    assert(not half:ritual_incomplete(), "and nothing is incomplete any more")
    -- The entry read back is one the game reads: its keys are the game's.
    local writes = {}
    half:save(function(folder, name, cards, drops, fusions, equips, rituals) writes = rituals return true end)
    assert(#writes == 1 and writes[1].result == 5 and writes[1].tributes[2] == 3, "it is handed to Save whole")

    -- The review's repros (tmp/agy_review2.md, defects 1 and 4): the screen before Save, after Save
    -- and a freshly opened project show the same rows, notes and warnings, and a second Save writes
    -- nothing more.

    -- 1A: a mod-added ritual with a gated entry and an own entry, taken out.
    saved_as_reopened({settings = {{key = "hard_only", type = "bool"}},
                       rituals = {{card = 5, tributes = {1}, result = 3, setting = "hard_only"},
                                  {card = 5, tributes = {1, 2}, result = 2}}},
                      function(g) g:set_ritual(5, nil, nil, nil) end,
                      "1A a mod-added ritual with a gated entry, taken out")
    -- 1A again, with no gated entry: the row of a ritual only the mod has goes.
    saved_as_reopened({rituals = {{card = 5, tributes = {1, 2}, result = 2}}},
                      function(g) g:set_ritual(5, nil, nil, nil) end,
                      "1A a mod-added ritual, taken out")
    -- 1B: a disc ritual whose card the mod makes no Ritual, edited.
    saved_as_reopened({cards = {{replace = 4, type = "Dragon"}}},
                      function(g) g:set_ritual(4, {1, 1, 1}, nil, 2) end,
                      "1B a disc ritual whose card is no Ritual, edited")
    -- 4A: a mod-added [gated, own] ritual, As on the disc.
    saved_as_reopened({settings = {{key = "hard_only", type = "bool"}},
                       rituals = {{card = 5, tributes = {1}, result = 3, setting = "hard_only"},
                                  {card = 5, tributes = {2, 3}, result = 6}}},
                      function(g) g:set_ritual(5, nil, nil, "disc") end,
                      "4A a mod-added [gated, own] ritual, As on the disc")
    -- 4B: a disc ritual [gated, own], As on the disc.
    saved_as_reopened({settings = {{key = "hard_only", type = "bool"}},
                       rituals = {{card = 4, tributes = {1, 2, 3}, result = 6, setting = "hard_only"},
                                  {card = 4, tributes = {5, 2, 3}, result = 1}}},
                      function(g) g:set_ritual(4, nil, nil, "disc") end,
                      "4B a disc ritual [gated, own], As on the disc")
    -- 4C1: a gated-only row, taken out: the gated rule is untouched, so nothing changes and the row stays.
    saved_as_reopened({settings = {{key = "hard_only", type = "bool"}},
                       rituals = {{card = 5, tributes = {1}, result = 3, setting = "hard_only"}}},
                      function(g) g:set_ritual(5, nil, nil, nil) end,
                      "4C1 a gated-only row, taken out")
    -- 4C2: a gated entry of a disc ritual, its result picked and then put back to the disc's.
    saved_as_reopened({settings = {{key = "hard_only", type = "bool"}},
                       rituals = {{card = 4, tributes = {1, 2, 3}, result = 6, setting = "hard_only"}}},
                      function(g)
                          g:set_ritual(4, {1, 2, 3}, nil, 5)
                          g:set_ritual(4, {1, 2, 3}, nil, 5)
                      end,
                      "4C2 a gated disc entry, its result put back to the disc's")

    -- 2: a tribute's "defense_gt_attack": null -- the game wants a JSON bool there and drops the
    -- entry -- so the entry is never the editor's own -- and the card is locked (the editor cannot
    -- read it): nothing is written for it, and the hand-written entry stays as it is.
    local def_null = setmetatable({defense_gt_attack = false}, {__null = {defense_gt_attack = true}})
    local defended = ritualed({rituals = {{card = 4, tributes = {def_null}, result = 3}}})
    assert(#defended:ritual_notes(4) == 1, "a null defense_gt_attack is dropped, with why: " .. #defended:ritual_notes(4))
    assert(not (defended.ritual_file[1] and defended.ritual_file[1].own), "and it is not the editor's own entry")
    assert(defended:ritual_of(4).locked == "entry", "the card is locked")
    defended:set_ritual(4, {1, 2, 3}, nil, 6)
    assert(#defended:ritual_edits() == 0, "and nothing is written for it: " .. #defended:ritual_edits())
    local kept_null = defended.ritual_items[1].tributes[1]
    assert(kept_null.defense_gt_attack == false and getmetatable(kept_null).__null.defense_gt_attack,
           "the hand-written entry is kept as it was, its null too")

    -- 3: a pending ritual change of a card no longer played as a ritual (its type changed on the Cards
    -- tab) is not written, does not block Save as incomplete and is not shown -- but it is kept, so
    -- giving the card its type back brings the change back.
    local away = ritualed()
    away:set_ritual(4, {1, 1, 1}, nil, 2)
    assert(#away:ritual_edits() == 1 and away:ritual_of(4).result == 2, "the change is pending")
    away:set(4, "type", 0)
    assert(#away:ritual_edits() == 0, "a card no longer a ritual writes nothing: " .. #away:ritual_edits())
    assert(not away:ritual_incomplete(), "and it is no incomplete change blocking Save")
    assert(away:ritual_of(4) == nil or away:ritual_of(4).result ~= 2, "nor is it shown")
    assert(not away:ritual_unsaved(), "and nothing of it is unsaved")
    away:set(4, "type", 22)
    assert(#away:ritual_edits() == 1 and away:ritual_of(4).result == 2, "the type back: the change is back")
    -- The incomplete variant: the same, and the card's own half recipe is kept too.
    local half_away = ritualed()
    half_away:set_ritual(4, {2, 3}, nil, nil)
    assert(half_away:ritual_incomplete(), "the half recipe is incomplete")
    half_away:set(4, "type", 0)
    assert(not half_away:ritual_incomplete(), "a card no longer a ritual blocks no Save")
    assert(half_away:ritual_incomplete_text() == nil, "and nothing is said of it: " .. tostring(half_away:ritual_incomplete_text()))
    half_away:set(4, "type", 22)
    assert(half_away:ritual_incomplete(), "the type back: the half recipe is back")

    -- A LOCKED card takes no edit: set_ritual refuses it (returns false) and records nothing, so no
    -- half recipe of it can keep Save blocked for ever, nor show as a row's answer.
    local locked = ritualed({rituals = {{card = 4, tributes = {1}, result = "other_mod:card:1"}}})
    assert(locked:ritual_of(4) and locked:ritual_of(4).locked, "the card is locked")
    assert(locked:set_ritual(4, {2, 3}, nil, nil) == false, "set_ritual refuses a locked card")
    assert(#locked.ritual_screen == 0, "and records nothing: " .. #locked.ritual_screen)
    assert(not locked:ritual_incomplete(), "so nothing of it is incomplete")
    assert(locked:ritual_incomplete_text() == nil, "nor said of it: " .. tostring(locked:ritual_incomplete_text()))

    -- 1 (speed): the last entry of each card is found in one pass, not by scanning forward for each
    -- entry -- and a letter typed on the Cards tab reads the rituals not again. No time limit here:
    -- the work is counted (a pass over a long list is a few reads of it, not one per entry).
    local many_entries, count = {}, 400
    for i = 1, count do many_entries[i] = {card = (i % 2 == 0) and 3 or 4, tributes = {1}, result = 2} end
    local big = ritualed({rituals = many_entries})
    local looked = 0
    local number_of = big.number_of
    big.number_of = function(self, value) looked = looked + 1 return number_of(self, value) end
    local file = big:ritual_list(many_entries)
    assert(#file.file == count, "every entry is read: " .. #file.file)
    assert(looked <= 8 * count,
           "the last entry of each card is found in one pass: " .. looked .. " lookups for " .. count)
    -- One letter typed in a card's name: its type and effect are as they were, so the rituals are
    -- not read again; a type changed is.
    local typed = ritualed()
    typed:ritual_rows()
    local rereads = 0
    local read_rituals = typed.read_rituals
    typed.read_rituals = function(self, ...) rereads = rereads + 1 return read_rituals(self, ...) end
    typed:set(1, "name", "Blue-eyes White Dragok")
    assert(rereads == 0, "a name typed reads no ritual again: " .. rereads)
    typed:set(1, "type", 22)
    assert(rereads == 1, "a type changed reads the rituals again: " .. rereads)
end

local function decks_tests()
    local p = pooled({decks = {all = {[1] = 512}, ["SIMON MURAN"] = {[2] = 512, [1] = 0}}})
    assert(p:pool(1, "deck")[2] == 512 and p:pool(1, "deck")[1] == nil,
           "a decks entry: all scales every deck, then the named one's cards apply")
    assert(p:pool(2, "deck")[1] == 512, "all reaches every opponent's deck")
    assert(p:pool_changed(1, "deck") and p:deck_changed(1), "a deck change is shown")
    assert(not p:pool_changed(1, "pow") and p:opponent_changed(1), "the opponent is marked changed by its deck")

    -- A file-name table is not read: the deck stays the disc's, and nothing of it is written.
    local f = pooled({decks = "my-decks.json"})
    assert(not f:pool_changed(1, "deck") and not f:unsaved(), "a decks table given as a file is not read")

    -- A fixed deck is not a weighted pool: it is kept as written and shown read-only, its own cards and copies.
    local fixed = pooled({decks = {Teana = {fixed = true, [3] = 40}}})
    assert(not fixed:unsaved(), "a fixed deck is left untouched")
    assert(fixed:pool(2, "deck")[3] == 40 and next(fixed:pool(2, "deck"), 3) == nil,
           "the fixed deck's own cards are shown, not the disc's")
    assert(fixed:deck_read_only(2), "and its deck is read-only")
    assert(not fixed:deck_read_only(1), "another opponent's is not")
    fixed:set_weight(2, "deck", 1, 1)  -- what the screen does not offer, but a caller might
    assert(not fixed:pool_changed(2, "deck"), "a fixed deck takes no weight")

    -- A fixed deck the game does not use is no fixed deck to it: the weighted pool is what it deals, and the
    -- screen says why the fixed one is not used (tables.c read_fixed_deck: 40 cards; read_deck_entry: "fixed" true).
    local short = pooled({decks = {Teana = {fixed = true, [3] = 39}}})
    assert(short:fixed_why(2) == "it is 39 cards, not 40", "a fixed deck of 39 cards is not used")
    assert(not short:deck_read_only(2), "so the deck is the weighted pool")
    -- read_fixed_deck returns before read_pool is called (tables.c read_deck_entry): the entry is left out
    -- whole, its cards too, and the deck stays the disc's.
    assert(same(short:pool(2, "deck"), DISC_POOLS[2].deck), "and its cards are not applied: the disc's deck")
    local quoted = pooled({decks = {Teana = {fixed = "true", [3] = 40}}})
    assert(quoted:fixed_why(2) == "\"fixed\" is not true", "a \"fixed\" in quotes is not used either")
    -- The game drops the whole entry, its cards too (tables.c read_deck_entry): the deck stays the disc's.
    assert(not quoted:deck_read_only(2) and same(quoted:pool(2, "deck"), DISC_POOLS[2].deck),
           "the entry left out, so the disc's deck")
    -- A "fixed": false is no fixed deck: read_deck_entry reads the entry as a weighted pool.
    local false_fixed = pooled({decks = {Teana = {fixed = false, [3] = 40}}})
    assert(false_fixed:fixed_why(2) == "\"fixed\" is not true", "a \"fixed\": false is not a fixed deck")
    assert(same(false_fixed:pool(2, "deck"), Pools.apply(DISC_POOLS[2].deck, {[3] = 40}, false, true)),
           "a \"fixed\": false is the weighted pool the game deals")
    -- A "fixed": null is not: the game drops the whole entry (tables.c read_deck_entry), so it is no pool either.
    -- Lua gets a null as false, so the reader marks it in the object's metatable (editor_data.c push_json): the
    -- same metatable here, by hand.
    local null_entry = setmetatable({fixed = false, [3] = 40}, {__null = {fixed = true}})
    local null_fixed = pooled({decks = {Teana = null_entry}})
    assert(null_fixed:fixed_why(2) == "\"fixed\" is not true", "a null \"fixed\"")
    assert(same(null_fixed:pool(2, "deck"), DISC_POOLS[2].deck), "the whole entry dropped: the disc's deck")
    assert(not null_fixed:unsaved(), "and nothing of it to save")
    -- But a dropped entry takes nothing of an earlier one away: the game applies the entries in turn, and
    -- keeps the latest fixed deck it read (tables.c read_deck_entry returns, Tables_FixedDeck keeps it).
    local then_null = setmetatable(
        {all = {fixed = true, [3] = 40}, Teana = setmetatable({fixed = false, [4] = 512}, {__null = {fixed = true}})},
        {__order = {"all", "Teana"}})
    local kept_fixed = pooled({decks = then_null})
    assert(kept_fixed:fixed_used(2) and kept_fixed:pool(2, "deck")[3] == 40,
           "\"all\" made Teana's fixed deck, and the dropped entry after it leaves it: " ..
           tostring(kept_fixed:pool(2, "deck")[3]))
    assert(kept_fixed:fixed_why(2) == nil, "the dropped entry is no fixed deck, so none says why not")
    assert(fixed:fixed_why(2) == nil and fixed:fixed_used(2), "a fixed deck of 40 is used")
    -- A card with no copies is not a card of the deck shown (tables.c read_fixed_deck skips it)...
    local zero = pooled({decks = {Teana = {fixed = true, [3] = 40, [4] = 0}}})
    assert(zero:pool(2, "deck")[3] == 40 and zero:pool(2, "deck")[4] == nil, "a card of 0 copies is not shown")
    -- ...but the game counts it in the 40, so this deck is used (read_fixed_deck adds every count, a 0 too).
    assert(zero:fixed_why(2) == nil and zero:deck_read_only(2), "and it is still the 40 the game uses")

    -- "fixed": false is no fixed deck for the game: read_deck_entry scales it as a weighted pool like any other.
    local off = pooled({decks = {Teana = {fixed = false, [4] = 512}}})
    assert(off:fixed_why(2) == "\"fixed\" is not true", "a \"fixed\": false is not a fixed deck")
    assert(not off:deck_read_only(2), "so the weighted pool is shown")
    assert(same(off:pool(2, "deck"), Pools.apply(DISC_POOLS[2].deck, {[4] = 512}, false, true)),
           "the entry's card applied over the disc's deck, as the game applies it")
    -- An invalid fixed deck (39 cards) is no fixed deck: read_fixed_deck returns before read_pool, so the
    -- whole entry is left out and the deck stays the disc's.
    local forty = {fixed = true}
    for card = 1, 10 do forty[card] = 4 end
    forty[1] = 3   -- 39
    local invalid = pooled({decks = {Teana = forty}})
    assert(invalid:fixed_why(2) == "it is 39 cards, not 40", "39 cards is no fixed deck")
    assert(same(invalid:pool(2, "deck"), DISC_POOLS[2].deck), "and the entry is left out whole: the disc's deck")

    -- The game keeps the latest fixed deck it read: a later weighted entry of the same duelist does
    -- not unset it (Tables_FixedDeck), so the fixed deck is what it deals, and the screen shows it.
    local then_weighted = pooled({decks = {all = {fixed = true, [3] = 40}, Teana = {[4] = 512}}})
    assert(then_weighted:fixed_used(2), "a weighted entry after a fixed one does not unset it")
    assert(then_weighted:pool(2, "deck")[3] == 40 and then_weighted:pool(2, "deck")[4] == nil,
           "so the fixed deck is shown, not the weighted pool")

    -- A fixed deck whose total is not 40 is no deck to the game, and the entry is left out whole:
    -- a later one does not unset an earlier fixed deck either.
    local then_short = pooled({decks = {all = {fixed = true, [3] = 40}, Teana = {fixed = true, [4] = 39}}})
    assert(then_short:fixed_used(2) and then_short:pool(2, "deck")[3] == 40,
           "a 39-card fixed deck after a 40-card one leaves the 40-card one")

    -- An edit leaving fewer than 14 cards is refused whole by the game: the screen warns, and the pool stays
    -- as it was.
    local few = pooled({decks = {Jono = {[1] = 0}}})
    assert(few:deck_warning(3), "a deck under 14 cards is warned of")
    assert(#few:pool_cards(3, "deck") == 10, "the edit is refused whole: the deck stays as it was")
    assert(next((select(2, few:pool_cards(3, "deck")))) == nil, "and nothing in it is marked")
    local many = pooled()
    assert(#many:pool_cards(1, "deck") == 16 and not many:deck_warning(1), "16 cards are enough")
    -- The game refuses an entry leaving under 14 cards: once one lists cards enough to reach 2048 (tables.c
    -- apply, given >= POOL_TOTAL), the listed cards are the deck, and one card is not a deck.
    local thin = pooled({decks = {all = {[1] = 2048}}})
    assert(thin:deck_warning(1), "a deck the game would refuse is warned of")
    assert(#thin:pool_cards(1, "deck") == 16, "and what it deals is the deck as it was")

    -- What the file made of a deck is not written again; what the screen changes is, for that duelist only.
    p:set_weight(1, "deck", 2, 1024)
    assert(p:unsaved() and p:deck_changed(1), "a deck edited in the screen is unsaved")
    local writes = {}
    p:save(function(folder, name, cards, drops) writes[#writes + 1] = {folder, name, cards, drops} return true end)
    assert(writes[1][4][1] and writes[1][4][1].pool == "deck", "the deck is written in the drops' third argument")
    -- And it is the weight the screen shows: the game, applying it, deals that deck (not a scaled one).
    local written = writes[1][4][1].body
    assert(written[2] == p:pool(1, "deck")[2], "the card's weight as shown: " .. tostring(written[2]))
    assert(Pools.same(Pools.apply(DISC_POOLS[1].deck, written, written.replace == true, true), p:pool(1, "deck")),
           "the written deck, as the game applies it, is the one shown")
    assert(writes[1][4][2] == nil, "and a duelist changed nothing else is not written")
    assert(not p:unsaved(), "after a save nothing is unsaved")

    -- A deck another's entry reaches: what is written is worked out from what that entry leaves, so that the
    -- game, applying it after that entry, deals what was shown.
    local earlier = {replace = true}
    for card = 1, 14 do earlier[card] = 146 end   -- 14 cards the game scales to 2048
    local after = pooled({decks = {all = earlier}})
    assert(after:pool(1, "deck")[15] == nil, "the file's replace entry is the deck")
    after:set_weight(1, "deck", 2, 512)
    local after_shown = {}
    for card, weight in pairs(after:pool(1, "deck")) do after_shown[card] = weight end
    local after_writes = {}
    after:save(function(folder, name, cards, drops) after_writes[#after_writes + 1] = drops return true end)
    assert(after_writes[1][1].body[2] == 512 and after_writes[1][1].body.replace == nil, "the edit alone is written")
    local after_again = pooled({decks = {all = earlier, ["SIMON MURAN"] = after_writes[1][1].body}})
    assert(same(after_again:pool(1, "deck"), after_shown), "and deals what was shown")
end

-- --- equips ---------------------------------------------------------------
--
-- The disc's equip table is yfm.cards.equips, rows {equip, monster}; the mod's "equips" is
-- the game's own list of entries (notes/gameplay-tables.md). Of this test's cards, 4 (Dark
-- Hole) is an equip card: the others are monsters.

local EQUIP_CARD = 4
local DISC_EQUIPS = {{4, 1}, {4, 2}, {4, 3}, {4, 5}}
local function disc_equips(limit)
    local out = {}
    for i = 1, math.min(#DISC_EQUIPS, limit or #DISC_EQUIPS) do out[i] = DISC_EQUIPS[i] end
    return out
end

-- The test's cards with 4 an equip; `kinds` names others by type (a number) for a test of types, `bases`
-- a card's base id (what Tables_Equip reads a card rule for too), and `pairs` the disc's equip table
-- ({{equip, monster}, ...}) when a test needs another than DISC_EQUIPS.
local function equipped(manifest, kinds, bases, pairs)
    local function disc(id)
        local card = game.disc(id)
        -- A number is the card's type here (a type of a target's test); the disc's own card is not changed.
        local base = bases and bases[id]
        if id == EQUIP_CARD then return {name = card.name, type = Names.equip_type, base = base or id}
        elseif kinds and kinds[id] then return {name = card.name, type = kinds[id], base = base or id}
        elseif base then return {name = card.name, type = card.type, base = base}
        end
        return card
    end
    local source = {count = game.count + 5, disc = disc, equips = pairs and function() return pairs end or disc_equips}
    return Project.new(source, Names, "mods/x", "x", manifest)
end

local function equip_fits(p, equip, monster) return p:equip_table()[equip] and p:equip_table()[equip][monster] end

local function equip_tests()
    local p = equipped()
    assert(#p:equip_rows() == 4, "a row per disc pair, a repeated one once")
    assert(equip_fits(p, 4, 1) == true and equip_fits(p, 4, 2) == true and equip_fits(p, 4, 3) == true and
           equip_fits(p, 4, 5) == true, "each disc pair")
    assert(equip_fits(p, 4, 6) == nil, "a pair the disc does not have is not said to fit")
    assert(p:equip_name(1) == "Blue-eyes White Dragon", "a card by its name")
    -- A row is "mod" only when a mod entry decided its answer: the disc's own pairs are not the mod's.
    for _, row in ipairs(p:equip_rows()) do assert(not row.mod, "a disc pair the mod says nothing of: not mod") end

    -- A pair the mod adds is its (marked), a disc pair it takes out no longer fits (so is no row), but the
    -- removal is the mod's decision too.
    local m = equipped({equips = {{card = 4, add = {6}, remove = {2}}}})
    local marked = {}
    for _, row in ipairs(m:equip_rows()) do marked[row.equip .. "/" .. row.monster] = row.mod end
    assert(marked["4/6"] == true, "a pair the mod added is marked mod")
    assert(marked["4/1"] == nil or marked["4/1"] == false, "a disc pair the mod left alone is not")
    assert(marked["4/2"] == nil, "a pair the mod removed no longer fits, so is no row")
    assert(m:equip_decided_by_mod(4, 2), "yet its answer is the mod's")
    assert(not m:equip_decided_by_mod(4, 1), "and the untouched pair's is the disc's")

    -- The mod says a disc pair fits again: the row is back, and marked.
    local again = equipped({equips = {{card = 4, add = {2}}}})
    local again_mod
    for _, row in ipairs(again:equip_rows()) do if row.monster == 2 then again_mod = row.mod end end
    assert(again_mod == true, "a disc pair the mod answers again is marked mod")

    -- An add of a card the disc does not fit, a remove of one it does.
    local q = equipped({equips = {{card = 4, add = {6}}}})
    q:set_equip(4, 1, false)
    assert(equip_fits(q, 4, 6) == true and equip_fits(q, 4, 1) == false, "the entry decides the pair")
    assert(q:equip_changed(4, 6) and q:equip_changed(4, 1), "and the rows say so")
    assert(not q:equip_changed(4, 2), "a pair it does not name is the disc's")
    local edits = q:equip_edits()
    assert(#edits == 1 and edits[1].card == 4, "one entry")
    -- The file's own add of 6 is kept as it is, so the editor's entry holds only 1, taken out.
    assert(#edits[1].add == 0 and #edits[1].remove == 1 and edits[1].remove[1] == 1,
           "the removed card, the file's add of 6 left alone")

    -- The entry the file already has is not written again: a mod just opened has nothing unsaved.
    local same = equipped({equips = {{card = 4, add = {6}, remove = {1}}}})
    assert(equip_fits(same, 4, 6) == true and equip_fits(same, 4, 1) == false, "the file's entry is the table")
    assert(#same:equip_edits() == 0 and not same:unsaved(), "and nothing is written for it")

    -- replace true fits only what the entry's add names, and a named card there is surer than it.
    local r = equipped({equips = {{card = 4, replace = true, add = {1, 3}, remove = {2}}}})
    assert(equip_fits(r, 4, 1) == true and equip_fits(r, 4, 2) == false and equip_fits(r, 4, 3) == true and
           equip_fits(r, 4, 5) == false, "replace fits what is added, less the card named")
    assert(#r:equip_rows() == 2, "two pairs fit")

    -- A type is read by the game's own order, and within an entry a card is surer than a type.
    local t = equipped({equips = {{card = 4, add = {"Warrior"}, remove = {1}}}}, {[1] = Names.types[3]})
    assert(equip_fits(t, 4, 1) == false, "a card named beats the type of the same entry")

    -- The latest entry that says anything decides, a type of a later entry over an earlier card.
    local u = equipped({equips = {{card = 4, add = {2}}, {card = 4, add = {"Warrior"}}}}, {[3] = 3})
    assert(equip_fits(u, 4, 2) == true and equip_fits(u, 4, 3) == true, "the later type entry decides")

    -- An entry the editor cannot read stays in the file: not shown, and not written again.
    local s = equipped({equips = {{card = "no such card", add = {2}}, {setting = "x", card = 4}}})
    assert(#s:equip_edits() == 0, "nothing is written for a file the editor did not change")

    -- The screen: a pair set and saved.
    s:set_equip(4, 6, true)
    assert(s:equip_changed(4, 6), "a new pair is a change")
    assert(s:unsaved(), "and unsaved")
    local writes = {}
    s:save(function(folder, name, cards, drops, fusions, equips, rituals)
        writes[#writes + 1] = {folder, name, cards, drops, fusions, equips}
        return true
    end)
    assert(writes[1][6] and writes[1][6][1].card == 4 and writes[1][6][1].add[1] == 6, "the equips go with the cards")
    assert(not s:unsaved() and #s:equip_edits() == 0, "after a save nothing is written again")

    -- Taking a pair back to the disc's: the screen's entry gives the disc's answer (a later entry wins over the
    -- saved one, which still adds 6), so the pair is the disc's at once.
    s:set_equip(4, 6, nil)
    assert(not s:equip_changed(4, 6), "the screen's entry gives the disc's answer")
    -- Save: the own entry's add of 6 is overridden by the screen, and without that entry the disc already says 6
    -- does not fit, so the pair is dropped: the own entry is emptied and taken away (defect 3).
    local s_writes = {}
    s:save(function(folder, name, cards, drops, fusions, equips, rituals) s_writes[#s_writes + 1] = equips return true end)
    assert(#s_writes[1] == 1 and s_writes[1][1].card == 4 and #s_writes[1][1].add == 0 and
           #s_writes[1][1].remove == 0, "the pair dropped from the editor's entry")
    assert(not s:equip_changed(4, 6), "the entry written is the file's")
    assert(#s:equip_edits() == 0, "and nothing more is written for it")
    assert(s:written_equip(4) == nil, "the emptied own entry is gone from the file")
    local s_again = {}
    s:save(function(folder, name, cards, drops, fusions, equips, rituals) s_again[#s_again + 1] = equips return true end)
    assert(#s_again[1] == 0, "a second Save writes the same file: nothing")

    -- The own entry shrinks but stays: it holds two pairs, and one is taken back to the disc's.
    local shrink = equipped({equips = {{card = 4, add = {6, 8}, remove = {}}}})
    assert(equip_fits(shrink, 4, 6) == true and equip_fits(shrink, 4, 8) == true, "the own entry adds 6 and 8")
    shrink:set_equip(4, 8, nil)
    local shrink_edits = shrink:equip_edits()
    assert(#shrink_edits == 1 and #shrink_edits[1].add == 1 and shrink_edits[1].add[1] == 6 and
           #shrink_edits[1].remove == 0, "one pair left, the other dropped (the disc says 8 does not fit)")
    shrink:save(function() return true end)
    assert(equip_fits(shrink, 4, 6) == true and equip_fits(shrink, 4, 8) ~= true, "after Save: 6 fits, 8 does not")
    assert(#shrink:equip_edits() == 0, "a second Save writes the same file: nothing more")

    -- A rule matches the monster's base id too, and a rule of the equip's base or effect id is the equip's
    -- (tables.c equip_rule, Tables_Equip): the editor reads them alike (defect 4).
    local nb = equipped({equips = {{card = 4, add = {5}}}}, nil, {[6] = 5, [4] = 2})
    assert(equip_fits(nb, 4, 6) == true, "a card rule matches the monster's base id")
    assert(equip_fits(nb, 4, 6) == true, "and a rule of the equip is the equip's")
    -- The rule speaks for the equip whose base it is, not for the base itself: a rule for 2 is 4's when 4's
    -- base is 2, and a rule for 4 is not 2's (Tables_Equip reads a rule of the equip, its base and its effect).
    assert(equip_fits(nb, 2, 6) == nil, "a rule of the equip is not its base's")
    local nb2 = equipped({equips = {{card = 2, add = {6}}}}, {[2] = Names.equip_type}, {[4] = 2})
    assert(equip_fits(nb2, 4, 6) == true, "a rule of the equip's base id is the equip's")
    assert(equip_fits(nb2, 2, 6) == true, "and is its base's own")
    -- The three readers agree for every pair: the table, the file's answer and the file's without the own entry.
    for _, pair in ipairs({{4, 6}, {2, 6}, {4, 1}, {2, 1}, {4, 5}, {2, 5}}) do
        local equip, monster = pair[1], pair[2]
        local fits = equip_fits(nb2, equip, monster) == true
        assert(fits == nb2:equip_file_answer(equip, monster),
               "the table and the file agree on " .. equip .. "/" .. monster)
        assert(fits == nb2:equip_answer_without(equip, monster, 0),
               "the table and the file without the own entry agree on " .. equip .. "/" .. monster)
    end

    -- The mod's type of a card is the one read, not the disc's (Cards_Type): a card the mod makes an
    -- equip is read as an equip, and a type rule matches the type the mod gives the monster (fix 4).
    local made_equip = equipped({cards = {{replace = 2, type = "Equip"}}, equips = {{card = 2, add = {6}}}})
    assert(equip_fits(made_equip, 2, 6) == true, "a card the mod makes an equip is an equip")
    local made_type = equipped({cards = {{replace = 6, type = "Insect"}}, equips = {{card = 4, add = {"Insect"}}}},
                               {[6] = Names.types[3]})
    assert(equip_fits(made_type, 4, 6) == true, "a type rule matches the type the mod gives the monster")

    -- The disc's answer is CardRules_Equip's formula (fix 5), one test for each branch of it:
    --   as   = (a's type now is Equip and the disc type of its effect card is Equip) ? effect : 0
    --   fits = (as or not kind_changed(a)) and not kind_changed(b) and disc_table[as or base(a)][base(b)]
    local by_base = equipped(nil, {[2] = Names.equip_type}, {[2] = 4})
    assert(by_base:disc_equips(2, 1) == true, "as = 0, 2 unchanged: the disc's table by base ids (4 fits 1)")
    assert(by_base:disc_equips(2, 6) == false, "and no for a monster the table does not hold")
    assert(by_base:equip_file_answer(2, 1) == true and by_base:equip_answer_without(2, 1, 0) == true,
           "and the file's readers agree with it")
    -- 2 is a monster on the disc, so its kind changed too: as alone is enough ("as or not kind_changed(a)").
    local by_effect = equipped({cards = {{replace = 2, type = "Equip", effect = 4}}})
    assert(by_effect:disc_equips(2, 5) == true, "as = 4: an equip playing as a disc equip fits what that one fits")
    -- as reads the disc's type of the effect card (Cards_RetailType), not the mod's: 4 made a Magic stays an equip
    -- for it.
    local effect_changed = equipped({cards = {{replace = 2, type = "Equip", effect = 4}, {replace = 4, type = "Magic"}}})
    assert(effect_changed:disc_equips(2, 5) == true, "as reads the disc's type of the effect card")
    local changed_kind = equipped(nil, {[2] = Names.types[3]}, {[2] = 4})
    assert(changed_kind:disc_equips(2, 1) == false, "as = 0 and 2's kind changed: out of the disc's table")
    local changed_monster = equipped({cards = {{replace = 1, type = "Magic"}}})
    assert(changed_monster:disc_equips(4, 1) == false, "the monster's kind changed: out of it too")
    assert(changed_monster:disc_equips(4, 5) == true, "another monster is not")
    local changed_as_monster = equipped({cards = {{replace = 2, type = "Equip", effect = 4},
                                                 {replace = 1, type = "Magic"}}})
    assert(changed_as_monster:disc_equips(2, 1) == false, "with as too, a changed monster is out")

    -- A file entry the editor does not change is kept, and the game's answer for it is shown.
    local v = equipped({equips = {{card = 4, add = {"Dragon"}}}})
    local rows = v:equip_rows()
    assert(#rows >= 3, "the disc's pairs are still there")

    -- A type entry is not the editor's own: a Save that changes nothing else writes nothing for it (item 1).
    local w = equipped({equips = {{card = 4, add = {"Dragon"}}}})
    assert(#w:equip_edits() == 0, "a type entry is no edit")

    -- An entry is the editor's own only if it has exactly card, add and remove, the card a number, and every
    -- item of both lists a card number: a type entry, or one whose card is a text, is hand-written and stays.
    local typed = equipped({equips = {{card = 4, add = {"Warrior"}, remove = {}}}})
    assert(typed:written_equip(4) == nil, "a type entry is not the editor's own entry")
    typed:set_equip(4, 6, true)
    local typed_edits = typed:equip_edits()
    assert(#typed_edits == 1 and #typed_edits[1].add == 1 and typed_edits[1].add[1] == 6,
           "the type is not merged in as card 3: the new pair alone")
    local text_card = equipped({equips = {{card = "4", add = {6}, remove = {}}}})
    assert(text_card:written_equip(4) == nil, "a card written as a text is not the editor's own entry")
    text_card:set_equip(4, 7, true)
    local text_card_edits = text_card:equip_edits()
    assert(#text_card_edits == 1 and #text_card_edits[1].add == 1 and text_card_edits[1].add[1] == 7,
           "the hand-written add of 6 is not merged into: the new pair alone")
    local odd = equipped({equips = {{card = 4, add = {0}, remove = {}}}})
    assert(odd:written_equip(4) == nil, "a list item that is not a card is not the editor's own entry")
    -- A key written twice (the file keeps both in __order) is never the editor's own entry: the game reads one,
    -- the screen the other.
    local twice = {card = 4, add = {2}, remove = {}}
    setmetatable(twice, {__order = {"card", "add", "add", "remove"}})
    twice.add = {3}
    local doubled = equipped({equips = {twice}})
    assert(doubled:written_equip(4) == nil, "an entry with a key twice is not the editor's own entry")

    -- The own entry is the editor's only while it is the latest entry that can speak for the equip: a later one
    -- of the same card, of its base or of its effect id -- whatever it is -- makes it no own entry (the game
    -- reads the latest that says anything).
    local late = equipped({equips = {{card = 4, add = {6}, remove = {}}, {card = 4, replace = true}}})
    assert(late:written_equip(4) == nil, "a later entry of the card: no own entry")
    local gated = equipped({settings = {{key = "x"}},
                            equips = {{card = 4, add = {6}, remove = {}}, {card = 4, setting = "x", add = {7}}}})
    assert(gated:written_equip(4) == nil, "a later gated entry: no own entry")
    local unread = equipped({equips = {{card = 4, add = {6}, remove = {}}, {card = 4, bogus = 1}}})
    assert(unread:written_equip(4) == nil, "a later entry of unknown keys: no own entry")
    local other = equipped({equips = {{card = 4, add = {6}, remove = {}}, {card = 5, add = {7}}}})
    assert(other:written_equip(4) == 1, "a later entry of another equip: still the own entry")
    local based = equipped({equips = {{card = 4, add = {6}, remove = {}}, {card = 2, add = {7}}}}, nil, {[4] = 2})
    assert(based:written_equip(4) == nil, "a later entry of the equip's base id: no own entry")
    -- The real place: an unreadable entry first keeps its own, so the own entry is the 2nd of the file.
    local placed = equipped({equips = {{bogus = 1}, {card = 4, add = {6}, remove = {}}}})
    assert(placed:written_equip(4) == 2, "the own entry's place is the file's: " .. tostring(placed:written_equip(4)))
    assert(placed.equip_file[1].at == 2, "and the readable entry keeps its real place")

    -- Taking out a pair only the file added: the file's add stays, and a remove after it takes the pair away
    -- (item 2). The entry is written with the pair in "remove", since adds are read first.
    local y = equipped({equips = {{card = 4, add = {6}}}})
    assert(equip_fits(y, 4, 6) == true, "the file adds 6")
    y:set_equip(4, 6, false)
    assert(equip_fits(y, 4, 6) == false, "the screen takes it out")
    local y_edits = y:equip_edits()
    local said = {}
    for _, e in ipairs(y_edits) do said[#said + 1] = e.card .. " add " .. table.concat(e.add, ",") .. " remove " .. table.concat(e.remove, ",") end
    assert(#y_edits == 1 and #y_edits[1].add == 0 and #y_edits[1].remove == 1 and y_edits[1].remove[1] == 6,
           "written as a remove of 6: " .. table.concat(said, " "))
    y:save(function() return true end)
    local y_again = equipped({equips = {{card = 4, add = {6}}, y_edits[1]}})
    assert(equip_fits(y_again, 4, 6) == false, "after Save and re-open the pair does not fit")

    -- As on the disc of a pair the file changed: the disc's answer is written back (item 2).
    local z = equipped({equips = {{card = 4, remove = {1}}}})
    assert(equip_fits(z, 4, 1) == false, "the file removes 1, which the disc fits")
    z:set_equip(4, 1, nil)
    assert(equip_fits(z, 4, 1) == true, "the screen puts it back")
    local z_edits = z:equip_edits()
    assert(#z_edits == 1 and #z_edits[1].add == 1 and z_edits[1].add[1] == 1 and #z_edits[1].remove == 0,
           "written as an add of 1")
    z:save(function() return true end)
    local z_again = equipped({equips = {{card = 4, remove = {1}}, z_edits[1]}})
    assert(equip_fits(z_again, 4, 1) == true, "after Save and re-open the disc's answer")

    -- A bonus-only entry is kept when its card is edited (item 3): nothing of it is rewritten.
    local b = equipped({equips = {{card = 4, bonus = 300}}})
    b:set_equip(4, 6, true)
    local b_edits = b:equip_edits()
    assert(#b_edits == 1 and #b_edits[1].add == 1 and b_edits[1].add[1] == 6, "one entry, the new pair")
    assert(b:equip_file_answer(4, 1) == true, "the bonus entry says nothing of a fit: the disc's answer stays")

    -- Within one entry of equal rank the last rule wins, as the game reads it (item 4): a card rule then a type
    -- rule, for a monster of that type, is a remove.
    local k = equipped({equips = {{card = 4, add = {6}, remove = {6}}}}, {[6] = Names.types[3]})
    assert(equip_fits(k, 4, 6) == false, "the last of equals wins: does not fit")
    -- The discriminating case: a type add and a card remove of the same entry, for a monster of the type -- the
    -- card is the greater kind, so it wins whichever comes first.
    local k2 = equipped({equips = {{card = 4, add = {"Warrior"}, remove = {6}}}}, {[6] = Names.types[3]})
    assert(equip_fits(k2, 4, 6) == false, "the card remove wins over the type add")

    -- A "replace" is rank 0 of its entry: a type or card of the same entry wins over it whatever the file's
    -- order (review 3, defect 1: a card beats a type beats "replace").
    local rank_replace = equipped({equips = {{card = 4, replace = true, add = {6}, remove = {"Warrior"}}}})
    assert(equip_fits(rank_replace, 4, 6) == true and equip_fits(rank_replace, 4, 1) == false,
           "a card add beats the replace, a replace beats the disc")
    local rank_type = equipped({equips = {{card = 4, add = {6}, remove = {"Warrior"}}}}, {[6] = Names.types[3]})
    assert(equip_fits(rank_type, 4, 6) == true, "a card add beats a type remove of the same entry, in either order")
    local rank_type_first = equipped({equips = {{card = 4, remove = {"Warrior"}, add = {6}}}}, {[6] = Names.types[3]})
    assert(equip_fits(rank_type_first, 4, 6) == true, "the same, the type first in the file")

    -- A mod's "card_types" are types by id (review 3, defect 2): a declared type is read as its id, in a
    -- target and as a card's type -- id 24, or an id the disc has, renamed.
    local own_id = equipped({card_types = {types = {{id = 24, name = "Yokai"}}}, cards = {{replace = 6, type = "Yokai"}},
                             equips = {{card = 4, add = {"Yokai"}}}})
    assert(own_id:type_of(6) == 24 and equip_fits(own_id, 4, 6) == true, "a declared type is its id, in a card and a target")
    local renamed_id = equipped({card_types = {types = {{id = 0, name = "Wyrm"}}}, equips = {{card = 4, add = {"Wyrm"}}}})
    assert(renamed_id:type_of(1) == 0 and equip_fits(renamed_id, 4, 1) == true, "a renamed type is the disc id it renames")

    local g = equipped({settings = {{key = "x"}}, equips = {{setting = "x", card = 4}}})
    assert(#g:equip_edits() == 0, "a setting entry is no edit")
    g:set_equip(4, 6, true)
    local g_edits = g:equip_edits()
    assert(#g_edits == 1 and g_edits[1].card == 4, "the edit is the editor's")
    g:save(function() return true end)
    assert(#g:equip_edits() == 0, "and is not written again")

    -- A "setting" entry is a gate only as the game reads one (mods.c entry_used): a setting the mod declares
    -- in its own mod.json, with no "value" or a number one. The four forms of review 2's defect 5.
    local declares = {settings = {{key = "hard", type = "toggle"}}}
    local function under(entry, extra)
        local manifest = {settings = declares.settings, equips = {entry}}
        for key, value in pairs(extra or {}) do manifest[key] = value end
        return equipped(manifest)
    end
    -- 1. A "setting" the mod does not declare: the game warns and USES the entry, so it is read.
    local undeclared = under({card = 4, add = {6}, setting = "no_such_setting"})
    assert(equip_fits(undeclared, 4, 6) == true, "a setting the mod does not declare: the entry is used")
    assert(undeclared:equip_note(4) == nil, "and it is no gate to note")
    -- 2. An empty "setting": no gate either.
    local empty = under({card = 4, add = {6}, setting = ""})
    assert(equip_fits(empty, 4, 6) == true, "an empty setting: the entry is used")
    -- 3. A "value" that is not a number: the game warns and uses it too.
    local true_value = under({card = 4, add = {6}, setting = "hard", value = true})
    assert(equip_fits(true_value, 4, 6) == true, "a value that is not a number: the entry is used")
    -- 4. A declared setting whose "value" is a number: a gate, so its rule is not the table's, and the answer
    -- shown before it (the disc's here) is noted.
    local gate = under({card = 4, add = {6}, setting = "hard", value = 1})
    assert(equip_fits(gate, 4, 6) ~= true, "a declared setting with a number value: gated, not applied")
    assert(gate:equip_note(4) == "Another rule takes over while hard is set",
           "and noted: " .. tostring(gate:equip_note(4)))
    -- A gate before the shown answer is no note: the later entry wins anyway.
    local gate_before = equipped({settings = declares.settings,
                                  equips = {{card = 4, add = {6}, setting = "hard"}, {card = 4, remove = {6}}}})
    assert(gate_before:equip_note(4) == nil, "a gate before the answer: no note")
    -- A gate is never the editor's own entry, even when the game reads it as a gate: any entry with a "setting".
    assert(gate:written_equip(4) == nil, "a gated entry is not the editor's own")
    assert(undeclared:written_equip(4) == nil, "nor one with a setting that is no gate")
    -- The null "setting" (push_json gives it as false, which is ~= nil) is no gate either: the game uses it.
    local null_setting = under({card = 4, add = {6}, setting = false})
    assert(equip_fits(null_setting, 4, 6) == true, "a null setting (false in Lua): the entry is used")

    -- Idempotent: Save twice gives the same bytes (item 7). The file's add of 6 is kept as it is, so a Save that
    -- changes nothing in the screen writes nothing of the equips.
    local twice = equipped({equips = {{card = 4, add = {6}}}})
    local writes = {}
    local function save_twice()
        twice:save(function(folder, name, cards, drops, fusions, equips, rituals)
            writes[#writes + 1] = equips
            return true
        end)
        return writes[#writes]
    end
    assert(#save_twice() == 0, "nothing changed, nothing written")
    -- The pair the screen takes out is written once, and not again by the next Save.
    twice:set_equip(4, 6, false)
    local first = save_twice()
    assert(#first == 1 and first[1].remove[1] == 6 and first[1].card == 4, "the pair taken out")
    assert(#save_twice() == 0, "and nothing the second time")
    -- The file the first Save made has the old entry and the editor's.
    local reopened = equipped({equips = {{card = 4, add = {6}}, first[1]}})
    assert(#reopened:equip_edits() == 0, "nothing more to write after a Save")

    -- --- review 2: which card speaks for which ---
    -- A mod card's "effect" is read as a card (number_of): a name counts, as the game reads it
    -- (Cards_Reference), and it is one of the ids the card's rules are read for (effect_of, Tables_Equip).
    local effect_name = equipped({cards = {{replace = 2, type = "Equip", effect = "Dark Hole"}},
                                  equips = {{card = 4, add = {6}}}})
    assert(effect_name:effect_of(2) == 4, "a mod \"effect\" by name is card 4: " ..
           tostring(effect_name:effect_of(2)))
    assert(equip_fits(effect_name, 2, 6) == true, "a rule of the card it plays as is its rule")
    local effect_number = equipped({cards = {{replace = 2, type = "Equip", effect = 4}},
                                    equips = {{card = 4, add = {6}}}})
    assert(equip_fits(effect_number, 2, 6) == true, "a rule of the mod's effect id is its rule")

    -- The own entry is the latest that can speak for the equip in either direction: a later entry of a
    -- card that reads as the equip speaks for it too.
    local back = equipped({cards = {{replace = 2, type = "Equip", effect = 4}},
                           equips = {{card = 4, add = {6}, remove = {}}, {card = 2, remove = {1}}}})
    assert(back:written_equip(4) == nil, "a later entry of a card that reads as the equip: no own entry")
    -- A later entry of a card the disc does not have (a mod's copy) may read as the equip too: no own entry.
    local copy_late = equipped({cards = {{copy = 4, key = "sword2"}},
                                equips = {{card = 4, add = {6}, remove = {}}, {card = "x:sword2", remove = {6}}}})
    assert(copy_late:written_equip(4) == nil, "a later entry of a mod's copy: no own entry")
    -- A pair inherited from an equip edited in the same session can be taken out: 2 plays as 4, and when the
    -- screen takes 4's pair out, a pair 2 inherited from it can be taken out of 2 too (defect 5).
    local inherit = equipped({cards = {{replace = 2, type = "Equip", effect = 4}}, equips = {}})
    assert(equip_fits(inherit, 2, 1) == true, "2 plays as 4: it inherits 4's pair of 1")
    inherit:set_equip(4, 1, false)
    assert(equip_fits(inherit, 2, 1) == false, "4's pair taken out, 2 no longer has it")
    inherit:set_equip(2, 1, false)
    assert(equip_fits(inherit, 2, 1) == false, "and 2's can be taken out too")
    local inherit_edits = inherit:equip_edits()
    local inherit_file = {}
    for i, entry in ipairs(inherit_edits) do inherit_file[i] = {card = entry.card, add = entry.add, remove = entry.remove} end
    local inherit_again = equipped({cards = {{replace = 2, type = "Equip", effect = 4}}, equips = inherit_file})
    assert(equip_fits(inherit_again, 2, 1) == false, "after Save and re-open 2 does not fit 1: " .. #inherit_edits)

    -- The disc's pairs are seeded for every equip through disc_equips' rule: a card playing as another
    -- lists that one's monsters, and a monster is seeded for its base id too.
    local played = equipped({cards = {{replace = 2, type = "Equip", effect = 4}}})
    assert(equip_fits(played, 2, 1) == true, "an equip playing as 4 is seeded with 4's monsters")
    local base_monster = equipped(nil, nil, {[6] = 5})
    assert(equip_fits(base_monster, 4, 6) == true, "a monster is seeded for the base id the disc reads")

    -- A card changed on the Cards tab: the file's entries are read again, so an entry of a card that is
    -- no equip any more is no longer applied, and one of a card made an equip is.
    local recard = equipped({equips = {{card = 4, add = {6}, remove = {}}}})
    assert(equip_fits(recard, 4, 6) == true, "the file's entry fits 6")
    recard:set(4, "type", Names.types[3])
    assert(#recard.equip_file == 0, "an entry of a card that is no equip any more is not read")
    assert(equip_fits(recard, 4, 6) ~= true, "and does not fit")
    local made = equipped({equips = {{card = 2, add = {6}, remove = {}}}})
    assert(#made.equip_file == 0, "an entry of a card that is no equip is not read")
    made:set(2, "type", Names.equip_type)
    assert(#made.equip_file == 1, "a card made an Equip: its entry is read again")
    assert(equip_fits(made, 2, 6) == true, "and it fits")

    -- A change pending for a card that stops being an Equip is not written and not shown, but kept:
    -- the type given back brings it back.
    local pending = equipped()
    pending:set_equip(4, 6, true)
    assert(equip_fits(pending, 4, 6) == true, "the change is shown while the card is an equip")
    pending:set(4, "type", Names.types[3])
    assert(equip_fits(pending, 4, 6) ~= true, "a card that is no equip shows none of its changes")
    assert(#pending:equip_edits() == 0, "and none of it is written")
    assert(#pending.equip_screen == 1, "but the change is kept")
    pending:set(4, "type", Names.equip_type)
    assert(equip_fits(pending, 4, 6) == true, "the type given back brings it back")
    local pending_edits = pending:equip_edits()
    assert(#pending_edits == 1 and pending_edits[1].add[1] == 6, "and it is written then")
    -- The other way: a card that is no equip, made one, its change shown, then no equip again.
    local kept_back = equipped({equips = {{card = 4, add = {2}}}})
    kept_back:set_equip(4, 6, true)
    kept_back:set(4, "type", Names.types[3])
    kept_back:set(4, "type", Names.equip_type)
    assert(equip_fits(kept_back, 4, 6) == true, "the kept change is there after the type is given back")
    -- Save while it is no equip writes nothing of it, and the change is still pending after.
    local saved_none = equipped()
    saved_none:set_equip(4, 6, true)
    saved_none:set(4, "type", Names.types[3])
    local none_writes = {}
    saved_none:save(function(folder, name, cards_, drops, fusions, equips_)
        none_writes[#none_writes + 1] = equips_
        return true
    end)
    assert(#(none_writes[1] or {}) == 0, "Save writes nothing of a card that is no equip")
    assert(#saved_none.equip_screen == 1, "and the change is still pending")

    -- The equip cards are every card whose type in the mod is Equip, not only the disc table's.
    local listed = equipped({cards = {{replace = 2, type = "Equip"}, {replace = 3, type = "Equip"}}})
    local has_card = {}
    for _, id in ipairs(listed:equip_cards()) do has_card[id] = true end
    assert(has_card[2] and has_card[3] and has_card[4], "every card whose type in the mod is Equip is listed")
    assert(not has_card[1], "a card that is not an Equip is not")

    -- --- review 2: the forms the game reads ---
    -- "replace" is true for any number but 0, as Json_Bool reads it (tables.c: Json_Bool(..., 0)).
    local replace_one = equipped({equips = {{card = 4, replace = 1, add = {6}}}})
    assert(equip_fits(replace_one, 4, 1) == false, "replace: 1 is true, so a disc pair it does not add does not fit")
    assert(equip_fits(replace_one, 4, 6) == true, "and what it adds does")
    local replace_zero = equipped({equips = {{card = 4, replace = 0, add = {6}}}})
    assert(equip_fits(replace_zero, 4, 1) == true, "replace: 0 is false, the disc pair stays")
    -- A card written as text is a number only if it is all digits (Cards_Named, cards.c): no spaces,
    -- signs, hex or decimals.
    local text_card = equipped({equips = {{card = " 4 ", add = {6}}}})
    assert(#text_card.equip_file == 0, "\" 4 \" names no card")
    for _, text in ipairs({"+4", "0x4", "4.0", "4e0"}) do
        local odd = equipped({equips = {{card = text, add = {6}}}})
        assert(#odd.equip_file == 0, "\"" .. text .. "\" names no card")
    end
    local digits = equipped({equips = {{card = "4", add = {"5"}}}})
    assert(#digits.equip_file == 1, "\"4\" names card 4")
    -- A type target and a card's type resolve the mod's own types too ("card_types", cards.c), as
    -- the Rituals tab's do (declared_types, type_of).
    local own_type = equipped({card_types = {types = {{id = 24, name = "Yokai"}}},
                               equips = {{card = 4, add = {"Yokai"}}}})
    local fits_own = {}
    for _, monster in ipairs(own_type:equip_monsters(4)) do fits_own[monster] = true end
    assert(next(fits_own) ~= nil, "a type the mod declares is read in a target")
    local renamed = equipped({card_types = {types = {{id = 0, name = "Wyrm"}}}, equips = {{card = 4, add = {"Wyrm"}}}})
    assert(#renamed:equip_monsters(4) > 0, "a renamed type is read by its new name")
    local not_monster = equipped({card_types = {types = {{id = 22, name = "Odd"}}},
                                 equips = {{card = 4, add = {"Odd"}}}})
    assert(#not_monster:equip_monsters(4) == #equipped():equip_monsters(4), "a declared name of a non-monster type id is no type")
    -- A type text the mod declares is that type's id (defect 2 of review 3: "Yokai" is 24), so a card
    -- given it is of that type, and a text nothing has is no type at all.
    local declared_text = equipped({card_types = {types = {{id = 24, name = "Yokai"}}}, cards = {{replace = 4, type = "Yokai"}}})
    assert(declared_text:type_of(4) == 24, "a declared type text is its id: " .. tostring(declared_text:type_of(4)))
    assert(#declared_text:equip_cards() == 0, "so the card is no equip")
    local unresolved = equipped({cards = {{replace = 4, type = "Nothing"}}})
    assert(unresolved:type_of(4) == -1, "an unresolved type text is no type: " .. tostring(unresolved:type_of(4)))
    assert(#unresolved:equip_cards() == 0, "so the card is no equip")

    -- Only a change that can change an equip answer re-reads the equips (Project:touch): a name or attack typed
    -- in does not, a type does.
    local cheap = equipped({equips = {{card = 4, add = {6}}}})
    cheap:equip_edits()
    local reads = cheap.equip_reads or 0
    cheap:set(4, "name", "Renamed")
    cheap:set(4, "attack", 1234)
    cheap:set(4, "level", 7)
    assert((cheap.equip_reads or 0) == reads, "a name or attack change re-reads the equips")
    cheap:set(4, "type", Names.types[3])
    assert((cheap.equip_reads or 0) == reads + 1, "a type change does not re-read the equips")

    -- The mixed file again, with the forms the game reads: replace as a number, targets by name.
    local mixed_forms = equipped(
        {card_types = {types = {{id = 24, name = "Yokai"}}},
         equips = (function()
             local list = {}
             for i = 1, 60 do
                 local kind = i % 5
                 if kind == 0 then list[i] = {card = 4, add = {i % 10 + 1}}
                 elseif kind == 1 then list[i] = {card = 4, replace = i % 3, add = {"Warrior"}}
                 elseif kind == 2 then list[i] = {card = 3, replace = true}
                 elseif kind == 3 then list[i] = {card = 2, add = {"Yokai"}}
                 else list[i] = {card = 3, remove = {i % 10 + 1}} end
             end
             return list
         end)(), [61] = {card = 6, add = {1}}},
        {[1] = 1, [2] = 2, [5] = 1}, {[2] = 1, [5] = 4})
    local function plain_forms(p, value)
        if type(value) == "string" then
            for i = 0, 23 do
                if Names.types[i] and Names.types[i]:lower() == value:lower() then return "type", i end
            end
            for _, spec in ipairs((p.manifest_types or {})) do
                if spec.name:lower() == value:lower() then return "type", spec.id end
            end
        end
        return "card", value
    end
    mixed_forms.manifest_types = {{id = 24, name = "Yokai"}}
    local function slow_forms(p, equip, monster)
        local best
        local ids = {equip, p:base_of(equip), p:effect_of(equip)}
        local monster_type, base_monster = p:card(monster).type, p:base_of(monster)
        for order, entry in ipairs(p.equip_items or {}) do
            -- read_equips leaves out an entry whose card is not an equip card (equips[].card).
            local mine = p:type_of(entry.card) == Names.equip_type
            local of = false
            for _, id in ipairs(ids) do if entry.card == id then of = true end end
            if mine and of then
                local rules = {}
                local replace = entry.replace
                if type(replace) == "number" and replace ~= 0 then replace = true end
                if replace == true then rules[#rules + 1] = {kind = "any", allow = false} end
                for _, pass in ipairs({{key = "add", allow = true}, {key = "remove", allow = false}}) do
                    for _, value in ipairs(entry[pass.key] or {}) do
                        local kind, target = plain_forms(p, value)
                        rules[#rules + 1] = {kind = kind, target = target, allow = pass.allow}
                    end
                end
                for _, rule in ipairs(rules) do
                    local matches = rule.kind == "any" or (rule.kind == "type" and rule.target == monster_type) or
                                    (rule.kind == "card" and (rule.target == monster or rule.target == base_monster))
                    local rank = rule.kind == "card" and 2 or rule.kind == "type" and 1 or 0
                    if matches and (not best or order > best.order or (order == best.order and rank >= best.rank)) then
                        best = {order = order, rank = rank, allow = rule.allow}
                    end
                end
            end
        end
        return best and best.allow
    end
    for equip = 1, mixed_forms.game.count do
        for monster = 1, mixed_forms.game.count do
            local slow_answer = slow_forms(mixed_forms, equip, monster)
            if slow_answer ~= nil then
                assert(equip_fits(mixed_forms, equip, monster) == slow_answer,
                       "the forms agree with the slow one on " .. equip .. "/" .. monster)
            end
        end
    end

    -- written plainly here -- the latest entry that says anything decides; within it a card is surer than a
    -- type, and a type than "replace", the last of equals (src/pc/cards/tables.c equip_rule). A rule of a card
    -- is the rule of every equip that reads it (itself, its base, its effect: Tables_Equip).
    local mixed = equipped(
        {cards = {{replace = 3, type = "Equip"}, {replace = 2, type = "Equip", effect = 4}},
         equips = (function()
             local list = {}
             for i = 1, 120 do
                 local kind = i % 6
                 if kind == 0 then list[i] = {card = 4, add = {i % 10 + 1}}
                 elseif kind == 1 then list[i] = {card = 4, add = {"Warrior"}, remove = {2}}
                 elseif kind == 2 then list[i] = {card = 3, replace = true}
                 elseif kind == 3 then list[i] = {card = 4, replace = true, add = {1}}
                 elseif kind == 4 then list[i] = {card = 2, add = {3}}
                 else list[i] = {card = 3, add = {Names.types[1]}, remove = {i % 10 + 1}} end
             end
             return list
         end)()},
        {[1] = 1, [2] = 2, [5] = 1}, {[2] = 1, [5] = 4})
    local function plain_target(value)
        if type(value) == "string" then
            for i = 0, 23 do
                if Names.types[i] and Names.types[i]:lower() == value:lower() then return "type", i end
            end
        end
        return "card", value
    end
    -- What the mixed file says of a pair, the slow way: every entry, every rule, no index.
    local function slow(p, equip, monster)
        local best
        local ids = {equip, p:base_of(equip), p:effect_of(equip)}
        local monster_type, base_monster = p:card(monster).type, p:base_of(monster)
        for order, entry in ipairs(p.equip_items or {}) do
            local mine = false
            for _, id in ipairs(ids) do if entry.card == id then mine = true end end
            if mine then
                local rules = {}
                if entry.replace == true then rules[#rules + 1] = {kind = "any", allow = false} end
                for _, pass in ipairs({{key = "add", allow = true}, {key = "remove", allow = false}}) do
                    for _, value in ipairs(entry[pass.key] or {}) do
                        local kind, target = plain_target(value)
                        rules[#rules + 1] = {kind = kind, target = target, allow = pass.allow}
                    end
                end
                for _, rule in ipairs(rules) do
                    local matches = rule.kind == "any" or (rule.kind == "type" and rule.target == monster_type) or
                                    (rule.kind == "card" and (rule.target == monster or rule.target == base_monster))
                    local rank = rule.kind == "card" and 2 or rule.kind == "type" and 1 or 0
                    if matches and (not best or order > best.order or (order == best.order and rank >= best.rank)) then
                        best = {order = order, rank = rank, allow = rule.allow}
                    end
                end
            end
        end
        return best and best.allow
    end
    local said = 0
    for equip = 1, mixed.game.count do
        for monster = 1, mixed.game.count do
            local fast, slow_answer = equip_fits(mixed, equip, monster), slow(mixed, equip, monster)
            if slow_answer ~= nil then
                said = said + 1
                assert(mixed:equip_decided_by_mod(equip, monster), "a rule of the slow read is a mod answer: " ..
                       equip .. "/" .. monster)
                assert(fast == slow_answer, "the fast table is the slow one on " .. equip .. "/" .. monster .. ": " ..
                       tostring(fast) .. " " .. tostring(slow_answer))
            else
                assert(not mixed:equip_decided_by_mod(equip, monster), "no rule of the slow read, no mod answer: " ..
                       equip .. "/" .. monster)
            end
        end
    end
    assert(said > 0, "the mixed file says something")

    -- --- review 5 ---
    -- D1: a copy wanted out and its base wanted in, the copy first: the game reads an entry's adds before its
    -- removes (tables.c read_equips), so the remove of the copy must be decided after the add of its base.
    -- 7's base is 6: a card rule for 6 is a rule for 7 too.
    local both = equipped({equips = {}}, nil, {[7] = 6})
    assert(equip_fits(both, 4, 6) ~= true and equip_fits(both, 4, 7) ~= true, "neither 6 nor 7 fits at first")
    both:set_equip(4, 7, false)
    both:set_equip(4, 6, true)
    local both_edits = both:equip_edits()
    assert(#both_edits == 1 and #both_edits[1].add == 1 and both_edits[1].add[1] == 6 and
           #both_edits[1].remove == 1 and both_edits[1].remove[1] == 7,
           "the add of 6 and the remove of 7, which reads it: " .. #both_edits .. " entries")
    local both_writes = {}
    both:save(function(folder, name, cards, drops, fusions, equips, rituals)
        both_writes[#both_writes + 1] = equips
        return true
    end)
    local both_again = equipped({equips = both_writes[1]}, nil, {[7] = 6})
    assert(equip_fits(both_again, 4, 6) == true and equip_fits(both_again, 4, 7) == false,
           "both hold after Save: 6 fits, 7 does not")

    -- D2: a cycle with a stale own entry. 1 plays as 2 and 2 plays as 1, and the file has an own entry of 2
    -- adding 4. 1 is edited first (4 in), then 2 (4 too): 2's entry is rewritten, so its old one is gone from
    -- the list Save writes. Computing 1's entry while 2's OLD entry is still in the list reads 4 as already
    -- there, and then 2's entry -- the only one left saying 4 -- is emptied: 4 stops fitting.
    local cycle = equipped({cards = {{replace = 1, effect = 2}, {replace = 2, effect = 1}},
                           equips = {{card = 2, add = {4}, remove = {}}}}, {[2] = Names.equip_type}, nil, {{1, 4}})
    assert(equip_fits(cycle, 1, 4) == true and equip_fits(cycle, 2, 4) == true, "the file's entry of 2 adds 4")
    cycle:set_equip(1, 4, true)
    cycle:set_equip(2, 4, true)
    local cycle_writes = {}
    cycle:save(function(folder, name, cards, drops, fusions, equips, rituals)
        cycle_writes[#cycle_writes + 1] = equips
        return true
    end)
    local cycle_again = equipped({cards = {{replace = 1, effect = 2}, {replace = 2, effect = 1}},
                                  equips = cycle_writes[1]}, {[2] = Names.equip_type}, nil, {{1, 4}})
    assert(equip_fits(cycle_again, 1, 4) == true and equip_fits(cycle_again, 2, 4) == true,
           "both still fit 4 after Save: 2's entry says it: " .. #(cycle_writes[1] or {}) .. " entries")

    -- D2 again, the ids: 3 and 6 read as each other (6's base is 3): ids(3) is {3}, ids(6) is {6,3}. 3's add of
    -- 6 is written first, and then 6's entry must see it -- 6 reads as 3, so 3's entry is 6's too: a remove of 6
    -- in 6's entry is read after it, and 6 does not fit, while 3 still does (3 reads as 3, not 6).
    local ids_cycle = equipped({equips = {}}, {[3] = Names.equip_type, [6] = Names.equip_type}, {[6] = 3})
    assert(#ids_cycle:equip_ids(3) == 1 and ids_cycle:equip_ids(3)[1] == 3, "ids(3) is {3}")
    assert(#ids_cycle:equip_ids(6) == 2 and ids_cycle:equip_ids(6)[1] == 6 and ids_cycle:equip_ids(6)[2] == 3,
           "ids(6) is {6, 3}")
    ids_cycle:set_equip(3, 6, true)
    ids_cycle:set_equip(6, 6, false)
    local ids_writes = {}
    ids_cycle:save(function(folder, name, cards, drops, fusions, equips, rituals)
        ids_writes[#ids_writes + 1] = equips
        return true
    end)
    local ids_again = equipped({equips = ids_writes[1]}, {[3] = Names.equip_type, [6] = Names.equip_type}, {[6] = 3})
    assert(equip_fits(ids_again, 3, 6) == true and equip_fits(ids_again, 6, 6) == false,
           "after Save 3 fits 6, 6 does not: " .. #(ids_writes[1] or {}) .. " entries")

    -- D3 is a limit, not a fix: a 3-cycle of cards that read as each other (1 plays as 2, 2 as 3, 3 as 1) has
    -- no order of entries that holds every edit -- each entry is the later one for the next card, and the last
    -- is the first's. The order search is gone. What the screen shows is the real answer of the file Save
    -- writes, at once: before Save the projected file's, after Save the reopened project's, the same one. No
    -- pair is lost silently.
    local function three_cards()
        return {{replace = 1, effect = 2}, {replace = 2, effect = 3}, {replace = 3, effect = 1}}
    end
    local three_kinds = {[1] = Names.equip_type, [2] = Names.equip_type, [3] = Names.equip_type}
    local function same_answers(a, b)
        for equip = 1, #a do
            for monster = 1, #a[equip] do if a[equip][monster] ~= b[equip][monster] then return false end end
        end
        return true
    end
    local function answers(p)
        local out = {}
        for equip = 1, p.game.count do
            out[equip] = {}
            for monster = 1, p.game.count do out[equip][monster] = equip_fits(p, equip, monster) == true end
        end
        return out
    end
    local three = equipped({cards = three_cards(), equips = {}}, three_kinds)
    three:set_equip(1, 1, true)
    three:set_equip(2, 1, false)
    three:set_equip(3, 1, false)
    local shown = answers(three)
    assert(same_answers(shown, answers(equipped({cards = three_cards(), equips = three:equip_projected()}, three_kinds))),
           "the screen shows the file's answer before Save")
    local three_writes = {}
    three:save(function(folder, name, cards, drops, fusions, equips, rituals)
        three_writes[#three_writes + 1] = equips
        return true
    end)
    local three_again = equipped({cards = three_cards(), equips = three_writes[1]}, three_kinds)
    assert(same_answers(shown, answers(three_again)), "and after Save the reopened project's, the same")
    assert(not (equip_fits(three_again, 1, 1) == true and equip_fits(three_again, 2, 1) == false and
                equip_fits(three_again, 3, 1) == false),
           "the cycle does not hold all three edits: a documented limit")

    -- The order Save writes is the same every time: two Saves of the same edits on fresh projects write the
    -- same entries, in the same order (equip_order sorts its ids, never pairs()' order).
    local function cycle_entries()
        local each = equipped({cards = three_cards(), equips = {}}, three_kinds)
        each:set_equip(1, 1, true)
        each:set_equip(2, 1, false)
        each:set_equip(3, 1, false)
        local writes = {}
        each:save(function(folder, name, cards, drops, fusions, equips, rituals)
            writes[#writes + 1] = equips
            return true
        end)
        return writes[1]
    end
    local function entries_text(entries)
        local out = {}
        for i, entry in ipairs(entries or {}) do
            out[i] = entry.card .. " +" .. table.concat(entry.add, ",") .. " -" .. table.concat(entry.remove, ",")
        end
        return table.concat(out, " ")
    end
    local first_text, second_text = entries_text(cycle_entries()), entries_text(cycle_entries())
    assert(first_text == second_text, "two Saves of the same edits write the same: " .. first_text .. " / " .. second_text)

    -- A nil edit is kept nil, and Save resolves it: the disc's answer when it writes, not when it was made.
    -- Disc equip 1 fits 4; 1 made a Dragon, 4 set back to the disc (nil), then an Equip again: at Save the pair
    -- is the disc's, so nothing is written and 1 fits 4. Resolved at the edit, the nil was the Dragon's answer
    -- (false), and a remove of 4 was written.
    local late = equipped({equips = {}}, {[1] = Names.equip_type}, nil, {{1, 4}})
    assert(equip_fits(late, 1, 4) == true, "the disc equip 1 fits 4")
    late:set(1, "type", "Dragon")
    late:set_equip(1, 4, nil)
    late:set(1, "type", Names.equip_type)
    local late_writes = {}
    late:save(function(folder, name, cards, drops, fusions, equips, rituals)
        late_writes[#late_writes + 1] = equips
        return true
    end)
    assert(#(late_writes[1] or {}) == 0, "nothing is written: the nil is the disc's answer at Save")
    assert(equip_fits(late, 1, 4) == true, "and 1 fits 4")
end

-- --- duelists -------------------------------------------------------------
--
-- The mod's "duelists" (src/pc/free_duel/duelists.c read_one_duelist, read_duelists, place_pending):
-- identity entries edited in place, the game's reading of them the truth. The disc is `game` (5
-- cards); the stock duelists are 1 to 3 (`pools`, Simon Muran, Teana, Jono).

local function row_of(p, identity)
    for _, row in ipairs(p:duelist_rows()) do if row.identity == identity then return row end end
end

-- The members of an entry, in the order the file has them.
local function members(entry)
    local meta, out = getmetatable(entry), {}
    local order = type(meta) == "table" and meta.__order
    if type(order) == "table" then
        local seen = {}
        for _, name in ipairs(order) do if not seen[name] then seen[name] = true; out[#out + 1] = name end end
        return out
    end
    for name in pairs(entry) do out[#out + 1] = name end
    table.sort(out)
    return out
end

local function duelists_tests()
    local p = pooled({duelists = {
        {id = "dark", copy = "Simon Muran", name = "Dark Simon"},
        {id = "over", replace = "Teana", unlock = {wins = 2}, ai = {search = 10}},        {id = "bad", copy = 9},
        {id = "dark", copy = "2"},
        {copy = "1"},
    }})
    local rows = p:duelist_rows()
    assert(#rows == 5, "a row for every entry: " .. #rows)
    local dark = row_of(p, "dark")
    assert(dark and dark.base == 1 and dark.kind == "copy" and dark.name == "Dark Simon", "a copy: its base and own name")
    local over = row_of(p, "over")
    assert(over.base == 2 and over.kind == "replace", "a replace names the stock duelist it takes")
    assert(over.name == "Teana", "with no name of its own, the stock one: " .. tostring(over.name))
    local badges = table.concat(over.badges, ",")
    assert(badges == "ai,unlock", "its other keys are badges, sorted when the table has no file order: " .. badges)
    assert(rows[3].refused and rows[3].locked, "a copy of no stock duelist is refused: " .. tostring(rows[3].refused))
    assert(rows[3].refused:find("copy names no retail duelist", 1, true), "with the game's reason: " .. rows[3].refused)
    assert(rows[4].refused and rows[4].refused:find("already taken", 1, true), "a taken id is refused: " .. tostring(rows[4].refused))
    assert(rows[5] and not rows[5].refused and rows[5].positional, "an entry without an id is not refused: it is known by its place")
    assert(rows[5].base == 1, "and read: its base")
    assert(p:set_duelist_name("#4", "Named By Place") == true, "its name is edited in place: " .. tostring(row_of(p, "#4") and row_of(p, "#4").name))
    assert(row_of(p, "#4").name == "Named By Place", "and shown at once")
    assert(p:set_duelist_name("#4", nil) == true, "and back to its base's")
    assert(p:remove_duelist("#4") == true, "it may go when no entry without an id follows it")
    assert(p:unsaved(), "a removal is unsaved")
    assert(p:set_duelist_name("bad", "Nope") == false, "a refused row takes no edit")
    -- Put back what the checks above changed: the rest of the test reads the file as it was.
    p.duelist_removed, p.duelist_name_edits = {}, {}
    p:duelist_touched()

    local ordered = setmetatable({id = "over", replace = "Teana", unlock = {wins = 2}, ai = {search = 10}},
                                 {__order = {"id", "replace", "unlock", "ai", "name"}})
    local o = pooled({duelists = {ordered}})
    assert(o:set_duelist_name("over", "Teana Elder") == true, "an ordered entry takes a name")
    local kept
    o:save(function(_, _, _, _, _, _, _, duelists) kept = duelists[1] return true end)
    assert(kept.place == 1 and kept.name == "Teana Elder", "the edit names the entry's place, and its new name")
    local item = o.duelist_items[1]
    assert(item.name == "Teana Elder" and item.replace == "Teana", "the entry is the file's, renamed")
    local kept_members = members(item)
    assert(table.concat(kept_members, ",") == "id,replace,unlock,ai,name",
           "its keys in the file's order: " .. table.concat(kept_members, ","))
    assert(item.unlock ~= nil and item.ai ~= nil, "and its other keys kept")

    -- A name set in place keeps the entry's other keys and their order.
    assert(p:set_duelist_name("over", "Teana Elder") == true, "an unlocked row takes a name")
    assert(row_of(p, "over").name == "Teana Elder" and p:unsaved(), "shown at once, and unsaved")
    local written
    assert(p:save(function(folder, name, cards, drops, fusions, equips, rituals, duelists)
        written = duelists
        return true
    end), "the save writes")
    assert(type(written) == "table" and #written == 1, "one edit is handed to Save: " .. #(written or {}))
    local elder = written[1]
    assert(elder.place == 2 and elder.name == "Teana Elder" and elder.present ~= false,
           "the edited entry is named by its place, with its new name")
    assert(not p:unsaved(), "nothing is unsaved after Save")
    assert(row_of(p, "over").name == "Teana Elder", "and the row is the saved file's")

    -- An id is fixed, and an entry is removed whole -- but not before an entry without an id.
    local r = pooled({duelists = {{id = "a", copy = "1"}, {copy = "2"}, {id = "c", copy = "3"}}})
    assert(r:remove_duelist("a") == false, "a removal is refused while an entry without an id follows it")
    assert(row_of(r, "a").remove_why == "Removing it would renumber the entries after it", "with its note: " ..
        tostring(row_of(r, "a").remove_why))
    assert(r:remove_duelist("c") == true, "an entry after the no-id one may go")
    assert(r:remove_duelist("#1") == true, "and the no-id entry itself when none follows")
    assert(r:remove_duelist("#1") == false, "nothing to remove twice")
    assert(r:unsaved(), "a removal is unsaved")
    assert(p:remove_duelist("bad") == false, "a refused entry is not removed either")

    -- A duelist added is a copy of a stock one with an id of its own, appended.
    assert(p:add_duelist(1, "new", "New One") == true, "an added duelist")
    assert(row_of(p, "new").added and row_of(p, "new").base == 1, "its row, as a copy of 1")
    assert(p:add_duelist(1, "new") == false, "an id already in the mod is refused")
    assert(p:add_duelist(1, "bad") == false, "so is an id a refused row has: the identity is the mod's")
    assert(p:add_duelist(1, "dark") == false, "and one an entry pending removal has: Save writes it until then")
    assert(p:add_duelist(1, string.rep("a", 64)) == false, "an id of 64 letters is refused")
    assert(p:add_duelist(9, "other") == false, "a base out of the stock range is refused")
    local second
    assert(p:save(function(_, _, _, _, _, _, _, duelists) second = duelists return true end), "the save writes again")
    assert(second[#second].entry.id == "new" and second[#second].entry.copy == "Simon Muran", "the added entry is appended")
    assert(#second == 1, "the one edit left is handed to Save: " .. #second)
    assert(not p:unsaved(), "nothing left")
    local fresh = pooled({duelists = p.duelist_items})
    assert(#fresh:duelist_rows() == #p:duelist_rows(), "the saved project is one opened on the saved mod")

    -- A "duelists" given as a file is locked: nothing is read, and nothing is written.
    local file = pooled({duelists = "my-duelists.json"})
    assert(#file:duelist_rows() == 0, "a file's entries are not read")
    assert(file:duelists_note() == "Edit my-duelists.json: a duelists file is not read here", "the note names the file: " .. tostring(file:duelists_note()))
    assert(file:add_duelist(1, "x") == false and not file:unsaved(), "and it takes no edit")
    local saved = "none"
    file:save(function(_, _, _, _, _, _, _, duelists) saved = duelists return true end)
    assert(saved == nil, "nothing is written for it")

    -- A pending add removed before Save is dropped entirely: its rename too, nothing is left unsaved, and
    -- the id may be added again.
    local pending = pooled({duelists = {}})
    assert(pending:add_duelist(1, "made", "Made") == true, "an entry is added")
    assert(pending:set_duelist_name("made", "Renamed") == true, "and named")
    assert(pending:remove_duelist("made") == true, "it is removed before Save")
    assert(not pending:unsaved(), "nothing is left to write: " .. tostring(pending:duelist_unsaved()))
    assert(pending:add_duelist(1, "made") == true, "and its id may be added again")
    -- The adds after a removed one move up a place, their edits with them.
    local two = pooled({duelists = {}})
    assert(two:add_duelist(1, "one") == true and two:add_duelist(2, "two") == true, "two are added")
    assert(two:set_duelist_name("two", "Second") == true, "the second is named")
    assert(two:remove_duelist("one") == true, "the first is removed")
    local second = row_of(two, "two")
    assert(second and second.name == "Second", "the second keeps its name: " .. tostring(second and second.name))

    -- A name is under 32 bytes, as editor_data.c collect_duelists refuses it (strlen >= DUELIST_NAME_BYTES):
    -- the 31 ASCII letters are kept, one more is refused -- and a text of fewer characters but 32 bytes
    -- (two bytes each) is refused too, so the screen's 31-character field is not the only limit.
    local named_p = pooled({duelists = {{id = "a", copy = "1"}}})
    assert(named_p:set_duelist_name("a", string.rep("n", 31)) == true, "31 letters are kept")
    assert(named_p:set_duelist_name("a", string.rep("n", 32)) == false, "32 are refused")
    assert(named_p:set_duelist_name("a", string.rep("é", 16)) == false, "16 two-byte letters are 32 bytes: refused")
    assert(named_p:set_duelist_name("a", string.rep("é", 15)) == true, "15 of them are 30 bytes: kept")
    assert(named_p:add_duelist(1, "b", string.rep("n", 32)) == false, "an added duelist's 32-letter name is refused")

    -- A hand-written pool of an added duelist is left as it is: the drops and decks are not edited, so
    -- Save hands the writer nothing for them, and the C keeps every member no edit names
    -- (mod_project.c add_duelist: `else if (edit < 0) add_member(...)`). The file's members stay too.
    local keeper = pooled({duelists = {{id = "a", copy = "1"}},
                           drops = {["x:made"] = {pow = {[2] = 300}, all = {[1] = 500}}},
                           decks = {["x:made"] = {[1] = 3, fixed = true}}})
    assert(keeper:add_duelist(2, "made", "Made") == true, "an entry is added")
    assert(keeper:set_duelist_name("a", "A"), "and another entry renamed")
    local got_drops
    assert(keeper:save(function(_, _, _, drops)
        got_drops = drops
        return true
    end), "the save writes")
    assert(got_drops == nil or got_drops["x:made"] == nil,
           "the added duelist's hand-written drops are not written over by the editor")

    -- A "duelists" that is an object is no list either: locked, as a file's name is (its entries are named,
    -- not 1, 2, 3...: an object read from a file has `__order`, a table made by a script its names).
    local object = pooled({duelists = {a = {id = "a", copy = "1"}, b = {id = "b", copy = "2"}}})
    assert(object.duelist_lock == "not a list", "an object is locked: " .. tostring(object.duelist_lock))
    assert(#object:duelist_rows() == 0, "and it has no rows")
    assert(object:add_duelist(1, "x") == false and not object:unsaved(), "and it takes no edit")
    local wrote = "none"
    object:save(function(_, _, _, _, _, _, _, duelists) wrote = duelists return true end)
    assert(wrote == nil, "nothing is written for it")
    -- A table with a hole is no list either.
    local holed = pooled({duelists = {[1] = {id = "a", copy = "1"}, [3] = {id = "c", copy = "2"}}})
    assert(holed.duelist_lock == "not a list", "a list with a hole is locked: " .. tostring(holed.duelist_lock))
    assert(#holed:duelist_rows() == 0, "and it has no rows")
    -- A mod is never without a name; its other texts may be taken away.
    local told = pooled({name = "Mine", author = "Ana"})
    told:set_about("name", "")
    told:set_about("author", "")
    assert(told:about("name") == "Mine" and told:about("author") == "" and told.info_edits.author == "", "an empty name is none")
    -- An empty list is a list.
    local empty = pooled({duelists = {}})
    assert(empty.duelist_lock == nil and empty:add_duelist(1, "x") == true, "an empty list takes an add")
end

for _, test in ipairs({test1, test2, test3, test4, test5, test6, test7, test8, test9}) do test() end
names_tests()
search_tests()
test10() -- after the ones that read the disc, which counts its reads
art_tests()
if pools_path then drops_tests() decks_tests() duelist_pools_tests() end
if fusion_path then fusion_tests() ritual_tests() ritual_merge_tests() ritual_effect_tests() ritual_unread_tests() ritual_retype_tests() end
-- The Rituals tab against the game's reading, over random mods (tests/pc/editor_ritual_random_test.lua).
if fusion_path and ritual_random_path then dofile(ritual_random_path)(Project, Names) end
if equip_path then equip_tests() end
duelists_tests()
-- The Duelists tab against the game's reading, over random mods (tests/pc/editor_duelist_random_test.lua).
if duelist_random_path then dofile(duelist_random_path)(Project, Names) end
print("editor project: ok")
-- The random comparison, in this same run (dofile: same folder). It finds its file by this one's.
if random_path then
    dofile(random_path)(Project, Names, dofile((project_path:gsub("project%.lua$", "")) .. "added_cards.lua"))
end
