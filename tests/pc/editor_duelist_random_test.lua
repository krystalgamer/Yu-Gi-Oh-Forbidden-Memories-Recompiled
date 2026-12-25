-- Random mods, the Duelists tab against a plain reading of the game's list: a mod.json's "duelists"
-- entries as src/pc/free_duel/duelists.c read_one_duelist (~723-1009) reads them. The stock duelists
-- are a stand-in of 6 named ones (1 to 6, as Tables_DuelistNames in the game is 1 to 39). The mod's
-- "duelists" mixes every form: copies and replacements by id, number string and name; both keys
-- together; bases out of range; entries that are no object; ids long, repeated, absent, or not a
-- text; names; unknown keys; and the keys the editor keeps as badges (unlock, ai, ranks, portrait,
-- bust, replace_bust, tower_only, slot). Then random edits of the screen on unlocked entries (a
-- name, a removal, an added copy), and:
--   every edit holds:   after Save, the saved list has what the edit set;
--   the screen is the saved file:  every entry's row before Save = after Save = the reopened
--                       project's, each = the reference's;
--   the untouched entries:  an entry no edit speaks for has its row as it did before Save;
--   the kept entries:  every entry not edited is the file's, byte for byte (its JSON text).
-- The skip predicates (documented, and counted; each check prints its reasons):
--   every edit holds:
--     - an edit of an entry whose row is locked (no id, or refused): the screen writes nothing of it;
--     - another row has the same id: the first of that id is read, not this one.
--   the screen is the saved file:
--     - the row is locked: no answer the editor can show (over-locking is safe: nothing is written).
--   the untouched entries:
--     - an edit spoke for the entry: its row is the edit's, not the file's;
--     - the row is locked: the locked entries' check has it;
--     - another row has the same id: the first of that id is read, not this one.
-- Run from the end of editor_project_test.lua: dofile(...)(Project, Names).
return function(Project, Names)
    -- A seeded generator of its own (a Lehmer one: every product is exact in a double).
    local seed = 4711
    local function rand(n)
        seed = (seed * 48271) % 2147483647
        return seed % n + 1
    end
    local function chance(percent) return rand(100) <= percent end
    -- A marker for "no name" in a picked list (a list's # does not count nil).
    local CLEAR = {}
    local function pick(list) return list[rand(#list)] end

    -- The stock duelists and the disc: stand-ins.
    local STOCK = {[1] = "Simon Muran", [2] = "Teana", [3] = "Jono", [4] = "Seto", [5] = "Heishin", [6] = "Pegasus"}
    local COUNT = 6
    local DISC = {}
    for id = 1, 20 do
        DISC[id] = {name = "Card " .. id, type = 3, attack = id, defense = id, level = 1, attribute = 1,
                    star1 = 1, star2 = 1}
    end
    local function disc_card(id)
        local out = {}
        for key, value in pairs(DISC[id]) do out[key] = value end
        return out
    end
    local function new_project(manifest)
        return Project.new({count = #DISC, disc = disc_card}, Names, "mods/x", "x", manifest,
                           {count = COUNT, names = STOCK})
    end

    -- The mod as text, for a failure.
    local function show(value)
        if type(value) ~= "table" then
            if type(value) == "string" then return string.format("%q", value) end
            return tostring(value)
        end
        local keys = {}
        for key in pairs(value) do keys[#keys + 1] = key end
        table.sort(keys, function(a, b) return tostring(a) < tostring(b) end)
        local parts = {}
        for _, key in ipairs(keys) do parts[#parts + 1] = tostring(key) .. "=" .. show(value[key]) end
        return "{" .. table.concat(parts, ", ") .. "}"
    end

    -- --- the plain reference: the C, read slowly ------------------------------------------------------
    -- duelists.c same_letters (~119-134): letters and digits only, either case.
    local function words(text) return tostring(text):lower():gsub("[^%w]", "") end
    -- Duelists_Named (~676-692) over the stock names: a text of digits is that id (a valid one only),
    -- then the names by their letters, the lowest id first; any other text is no duelist.
    local function named(value)
        if type(value) ~= "string" then return nil end
        if value:match("^%d+$") then
            local id = tonumber(value)
            return id >= 1 and id <= COUNT and id or nil
        end
        for id = 1, COUNT do if words(value) == words(STOCK[id]) then return id end end
        return nil
    end

    -- read_one_duelist, entry by entry: its row, or the reason it returned early with.
    --   if (Json_TypeOf(entry) != JSON_OBJECT) { Mods_Note(... "an object, with a copy and a name"); return; }
    --   key = named ? named : Json_String(Json_Member(entry, "id"), NULL);
    --   if (key && strlen(key) >= KEY_MAX) { Mods_Note(... "is longer than %d letters"); return; }
    --   if (over) { target = Duelists_Named(Json_String(over, NULL));
    --               if (target <= 0 || target >= DUELISTS_RETAIL_COUNT) { Mods_Note(... "replace names no stock duelist (1-%d)"); return; }
    --               if (copy) Mods_Note(... "replace and copy together; copy is left out"); }
    --   base = over ? target : Duelists_Named(copy);
    --   if (base <= 0 || base >= DUELISTS_RETAIL_COUNT) { Mods_Note(... "copy names no retail duelist (1-%d)"); return; }
    --   identity = key ? "<mod>:<key>" : "<mod>:#<index>";
    --   if (taken_identity(identity)) { Mods_Note(... "is already taken"); return; }
    -- Duelists_Name (~161-168): its own "name" (a text), else its base's.
    local function reference_entry(entry, index, taken)
        local row = {at = index + 1}
        if type(entry) ~= "table" then
            row.identity = "#" .. index
            return row, "an object, with a copy and a name"
        end
        local id = type(entry.id) == "string" and entry.id or nil
        row.identity = id or ("#" .. index)
        -- Every key the editor does not edit is a badge, refused or not.
        row.badges = {}
        for key in pairs(entry) do
            if key ~= "id" and key ~= "copy" and key ~= "replace" and key ~= "name" then
                row.badges[#row.badges + 1] = key
            end
        end
        table.sort(row.badges, function(a, b) return tostring(a) < tostring(b) end)
        if id and #id >= Project.DUELIST_KEY_MAX then return row, "id longer than 63 letters" end
        if entry.replace ~= nil then
            local target = named(entry.replace)
            if not target then return row, "replace names no stock duelist" end
            row.kind, row.base, row.target = "replace", target, target
        end
        if not row.base then row.base = named(entry.copy) end
        if not row.base then return row, "copy names no retail duelist" end
        row.kind = row.kind or "copy"
        -- Duelists_Name (~164): an empty name is no name (`one->name[0]`), the base's is shown. And
        -- read_one_duelist (~793): an empty name has no glyphs, so the base's name is made for it too.
        row.name = type(entry.name) == "string" and entry.name ~= "" and entry.name or STOCK[row.base]
        if taken[row.identity] then return row, "already taken" end
        taken[row.identity] = true
        -- "An entry without an id of its own is identified by its place, which moves when the list is edited."
        -- Its name is edited in place; a removal is refused while it follows (project.lua remove_duelist).
        row.positional = not id
        return row
    end

    -- The reference's rows of a manifest, as the screen shows them.
    local function reference_rows(manifest)
        local out, taken = {}, {}
        for i, entry in ipairs(manifest.duelists or {}) do
            local row, why = reference_entry(entry, i - 1, taken)
            -- A refused entry is locked too: no edit of it is written (its id may be another's).
            if why then row.locked = true end
            out[#out + 1] = row
        end
        return out
    end

    local BADGES = {"unlock", "ai", "ranks", "portrait", "bust", "replace_bust", "tower_only", "odd"}
    local function random_entry()
        local roll = rand(20)
        if roll == 1 then return pick({"not an entry", 7, true}) end
        local entry = {}
        if chance(80) then
            entry.id = pick({"a", "b", "c", "dup", "x y", string.rep("l", 64), string.rep("m", 63)})
        end
        local kind = rand(4)
        -- read_one_duelist reads "copy" and "replace" with Json_String (no value for a number, a
        -- list, a null or a false: Duelists_Named(NULL) names no duelist):
        --   const char *copy = Json_String(Json_Member(entry, "copy"), NULL);
        --   const JsonValue *over = Json_Member(entry, "replace");
        --   target = Duelists_Named(Json_String(over, NULL));
        -- A member that is no text is one the game does not read as a name.
        local NOT_TEXT = {7, {1, 2}, true, false}
        local function a_text_or_nothing() return pick({NOT_TEXT[1], NOT_TEXT[2], NOT_TEXT[3], NOT_TEXT[4]}) end
        if kind == 1 then entry.replace = chance(30) and a_text_or_nothing() or pick({"Simon Muran", "2", "Jono", "Nobody", "0", "40"})
        elseif kind == 2 then entry.copy = chance(30) and a_text_or_nothing() or pick({"Simon Muran", "2", "Jono", "Nobody", "0"})
        elseif kind == 3 then
            entry.replace = pick({"Seto", "5"})
            entry.copy = pick({"1", "Teana"})
        else entry.copy = pick({"1", "2", "Pegasus"}) end
        -- An id that is no text is no id (`key = named ? named : Json_String(Json_Member(entry, "id"), NULL)`).
        if entry.id and chance(30) then entry.id = pick(NOT_TEXT) end
        -- Whether an id is a text is read before the members: a non-object's is never taken.
        if chance(10) then entry.unlock = nil end
        if chance(20) then entry.name = nil elseif chance(50) then entry.name = pick({"Dark One", "X", ""}) end
        if chance(40) then entry[pick(BADGES)] = pick({{wins = 1}, {search = 10}, {turns = {{1, 2}}}, "art.png", 0, true}) end
        if chance(15) then entry.slot = pick({40, 45, 41, 3}) end
        -- A JSON null member, as a file's reaches Lua: false, with the name in the metatable's __null
        -- (editor_data.c push_json). Json_String of it is no name, as of a false.
        if chance(10) then
            local name = pick({"name", "copy", "replace", "id"})
            entry[name] = false
            local meta = getmetatable(entry) or {}
            meta.__null = meta.__null or {}
            meta.__null[name] = true
            setmetatable(entry, meta)
        end
        return entry
    end
    local function random_mod()
        local manifest = {id = "m", name = "M"}
        if chance(10) then manifest.duelists = "my-duelists.json" else
            manifest.duelists = {}
            for _ = 1, rand(8) do manifest.duelists[#manifest.duelists + 1] = random_entry() end
        end
        return manifest
    end

    local counts = {}
    local function count(check, checked, skipped)
        local each = counts[check] or {checked = 0, skipped = 0, why = {}}
        each.checked, each.skipped = each.checked + checked, each.skipped + skipped
        counts[check] = each
    end
    local function skip(check, reason, n)
        local each = counts[check] or {checked = 0, skipped = 0, why = {}}
        each.why[reason] = (each.why[reason] or 0) + (n or 1)
        counts[check] = each
    end

    -- The rows of a project, in order, each as one value: what the screen shows and edits.
    local function rows(project)
        local out = {}
        for _, row in ipairs(project:duelist_rows()) do
            out[#out + 1] = {identity = row.identity, key = row.key, base = row.base, kind = row.kind, name = row.name,
                             locked = row.locked and true or nil, note = row.locked_why, refused = row.refused,
                             badges = table.concat(row.badges or {}, ","), index = #out + 1}
        end
        return out
    end
    local function row_text(row)
        if not row then return "none" end
        return show({identity = row.identity, base = row.base, kind = row.kind, name = row.name, locked = row.locked,
                     note = row.note, badges = row.badges})
    end
    -- Whether a row is the reference's: the same identity, base, kind and name; locked only where the
    -- reference says the entry has no id.
    local function same_row(row, ref)
        if not row or not ref then return row == ref end
        if row.identity ~= ref.identity or row.base ~= ref.base or row.kind ~= ref.kind or row.name ~= ref.name then
            return false
        end
        if (row.locked ~= nil) ~= (ref.locked == true) then return false end
        return row.badges == table.concat(ref.badges or {}, ",")
    end
    -- A row by its place: an id two rows have is told apart by its row, never by its identity.
    local function find(list, identity, at)
        if at then
            local row = list[at]
            if row and row.identity == identity then return row end
            return nil
        end
        for _, row in ipairs(list) do if row.identity == identity then return row end end
    end
    -- The identities more than one row has: a row of one cannot be told from another's by its id.
    local function repeated(list)
        local seen, twice = {}, {}
        for _, row in ipairs(list) do
            if seen[row.identity] then twice[row.identity] = true end
            seen[row.identity] = true
        end
        return twice
    end

    local clears_all, both = 0, 0 -- names taken away; mods that both remove and add in one Save
    for number = 1, 300 do
        local manifest = random_mod()
        local p = new_project(manifest)
        local start = rows(p)
        local start_ref = reference_rows(manifest)
        if type(manifest.duelists) ~= "table" then
            assert(#start == 0, "a file-name \"duelists\" has no rows")
        else
            assert(#start == #start_ref, string.format("mod %d: %d rows, the reference %d", number, #start, #start_ref))
            for i, ref in ipairs(start_ref) do
                if not same_row(start[i], ref) then
                    error(string.format("mod %d: the row %d is %s, the reference %s\n  the mod: %s", number, i,
                        row_text(start[i]), row_text(ref), show(manifest)), 0)
                end
            end
        end

        -- Random edits of the screen: on unlocked rows only (a locked one writes nothing: checked below), one
        -- (the names taken away, counted and printed at the end)
        local clears = 0
        -- edit to an identity at most (a second would speak of a row the first changed).
        local edits = {}
        local spoken = {}
        if type(manifest.duelists) == "table" then
            for _ = 1, rand(3) do
                local list = p:duelist_rows()
                local row = list[rand(math.max(#list, 1))]
                if row and not row.locked and not spoken[row.identity] then
                    spoken[row.identity] = true
                    local what = rand(3)
                    if what == 1 then
                        -- A name, an empty one (no name), or CLEAR: its name taken away (nil). A
                        -- list's # does not count nil, so the taken-away case is a marker mapped to nil.
                        local picked = pick({"Renamed", "Another Name", "", CLEAR})
                        local name = picked -- (not `picked == CLEAR and nil or picked`: nil is false, so it would give CLEAR)
                        if picked == CLEAR then name = nil end
                        if p:set_duelist_name(row.identity, name) then
                            if picked == CLEAR then clears = clears + 1 end
                            edits[#edits + 1] = {identity = row.identity, key = row.key, name = name, cleared = picked == CLEAR}
                        end
                    elseif what == 2 then
                        if p:remove_duelist(row.identity) then
                            edits[#edits + 1] = {identity = row.identity, removed = true, added = row.added,
                                                 positional = row.positional or false}
                        end
                    else
                        local base, id = pick({1, 2, 5}), "made" .. rand(1000)
                        local name = chance(50) and "Made" or nil
                        if p:add_duelist(base, id, name) then
                            spoken[id] = true
                            edits[#edits + 1] = {identity = id, added = true, base = base, name = name}
                        end
                    end
                end
            end
        end
        -- Half the mods both remove and add in one Save (only then are the adds' places told apart): if the
        -- random edits left one of the two out, it is made, on a row that takes it.
        local function take_remove(row)
            if not p:remove_duelist(row.identity) then return false end
            -- An entry removed before Save is gone whole, its earlier edits with it (a rename of it is
            -- dropped: duelist_value writes the removal, not the name; an add is dropped from the
            -- list): those edits say so, and the removal's is checked.
            for _, earlier in ipairs(edits) do
                if earlier.key == row.key or (earlier.added and earlier.identity == row.identity) then
                    earlier.removed = true
                end
            end
            edits[#edits + 1] = {identity = row.identity, removed = true, added = row.added,
                                 positional = row.positional or false}
            return true
        end
        local function both_made()
            local has_remove, has_add = false, false
            for _, each in ipairs(edits) do
                if each.added and not each.removed then has_add = true
                elseif each.removed then has_remove = true end
            end
            return has_remove, has_add
        end
        if chance(50) then
            local has_remove, has_add = both_made()
            if not has_remove then
                for _, row in ipairs(p:duelist_rows()) do
                    if not row.locked and take_remove(row) then has_remove = true; break end
                end
            end
            if not has_add then
                local base, id = pick({1, 2, 5}), "made" .. rand(1000)
                local name = chance(50) and "Made" or nil
                if p:add_duelist(base, id, name) then
                    edits[#edits + 1] = {identity = id, added = true, base = base, name = name}
                    has_add = true
                end
            end
            if has_remove and has_add then both = both + 1 end
        end
        local before_save = rows(p)
        p:duelist_projected()
        local keys_of_projection = {}
        for i, key in ipairs(p.duelist_keys or {}) do keys_of_projection[i] = key end
        local written
        local ok, why = p:save(function(folder, name, cards, drops, fusions, equips, rituals, duelists)
            written = duelists
            return true
        end)
        if not ok then error("mod " .. number .. ": Save fails: " .. tostring(why), 0) end
        local after = rows(p)
        local saved = {}
        for key, value in pairs(manifest) do saved[key] = value end
        saved.duelists = manifest.duelists
        -- What Save writes of the list, as mod_project.c add_duelists makes it: every old entry by
        -- its place, less the removed ones, the named ones renamed, then the added ones.
        if type(written) == "table" and type(manifest.duelists) == "table" then
            local renamed, removed = {}, {}
            for _, each in ipairs(written) do
                if each.place then
                    -- A name taken away is written as no "name" member at all (add_duelist_entry), which
                    -- the edit has as name = nil: renamed[place] is false then, and is no name.
                    if each.present == false then removed[each.place] = true
                    elseif each.name == nil then renamed[each.place] = false -- a name taken away
                    else renamed[each.place] = each.name end
                end
            end
            local out = {}
            for i, entry in ipairs(manifest.duelists) do
                if not removed[i] then
                    if renamed[i] ~= nil and type(entry) == "table" then
                        local copy = {}
                        for key, value in pairs(entry) do copy[key] = value end
                        copy.name = renamed[i] or nil -- false: the name taken away, no "name" member
                        out[#out + 1] = copy
                    else
                        out[#out + 1] = entry
                    end
                end
            end
            for _, each in ipairs(written) do if each.entry then out[#out + 1] = each.entry end end
            saved.duelists = out
        end
        local reopened = rows(new_project(saved))

        -- The kept entries: every entry no edit speaks for is the file's, byte for byte (its JSON text),
        -- whatever its row: locked, refused or plain.
        local edited_ids = {}
        for _, each in ipairs(edits) do edited_ids[each.identity] = true end
        local kept_checked, kept_skipped = 0, 0
        if type(manifest.duelists) == "table" then
            for i, entry in ipairs(manifest.duelists) do
                local row = start[i]
                if row and edited_ids[row.identity] then
                    kept_skipped = kept_skipped + 1
                    skip("the kept entries", "the entry was edited")
                else
                    kept_checked = kept_checked + 1
                    local at
                    for j, now in ipairs(saved.duelists or {}) do if now == entry then at = j end end
                    if not at then
                        error(string.format("mod %d: the entry %d is gone from the saved list\n  the mod: %s", number, i,
                            show(manifest)), 0)
                    elseif show(saved.duelists[at]) ~= show(entry) then
                        error(string.format("mod %d: the entry %d is changed by Save\n  was: %s\n  now: %s", number, i,
                            show(entry), show(saved.duelists[at])), 0)
                    end
                end
            end
        end
        count("the kept entries", kept_checked, kept_skipped)

        -- Locked rows: Save writes nothing of them, and their entries are unchanged.
        local locked_checked, locked_skipped = 0, 0
        for i, row in ipairs(start) do
            if row.locked then
                locked_checked = locked_checked + 1
                local entry = type(manifest.duelists) == "table" and manifest.duelists[i]
                local still = false
                for _, now in ipairs(saved.duelists or {}) do if now == entry then still = true end end
                if not still then
                    error(string.format("mod %d: the locked entry %d is not in the saved list\n  the mod: %s", number, i,
                        show(manifest)), 0)
                end
            elseif edited_ids[row.identity] then
                locked_skipped = locked_skipped + 1
                skip("the locked entries", "an edit touched the entry")
            end
        end
        count("the locked entries", locked_checked, locked_skipped)

        -- Every edit holds: the saved list has what the edit set. A removal or an add is checked by
        -- count of entries, since identities are refused when repeated (add_duelist) and a removed
        -- entry's id is no other's.
        local edit_checked, edit_skipped = 0, 0
        local function entries_with_id(id)
            local n = 0
            for _, now in ipairs(saved.duelists or {}) do if type(now) == "table" and now.id == id then n = n + 1 end end
            return n
        end
        -- The adds after a removed one move up a place: an added row is looked for from the end, the
        -- last one of its id being the latest add (its id is the mod's while it is there).
        local function last_of(list, identity)
            for i = #list, 1, -1 do if list[i].identity == identity then return list[i] end end
        end
        for i, each in ipairs(edits) do
            do
                local row
                if each.key and not each.added and not each.removed then
                    for _, now in ipairs(before_save) do if now.key == each.key then row = now end end
                elseif each.added then
                    row = last_of(after, each.identity)
                else
                    row = find(after, each.identity)
                end
                if each.removed then
                    edit_checked = edit_checked + 1
                    -- A later entry of the same id (a refused duplicate) stays: one fewer than before.
                    local was = each.added and 1 or 0
                    for _, row in ipairs(start) do if row.identity == each.identity then was = was + 1 end end
                    local now = entries_with_id(each.identity)
                    local want
                    if each.added then want = 0
                    elseif each.positional then want = 0
                    else want = was - 1 end
                    if now ~= want then
                        error(string.format("mod %d: the removed %s: %d entries of its id are saved, wanted %d",
                            number, each.identity, now, want), 0)
                    end
                elseif row then
                    edit_checked = edit_checked + 1
                    local want = each.name
                    if each.added then want = each.name or STOCK[each.base] end
                    -- A name taken away (or an empty one) is no name: the game shows its base's (Duelists_Name),
                    -- and the entry's own name is no longer in the file.
                    if each.cleared or want == "" then want = STOCK[row.base] end
                    if each.cleared and type(row.name) == "string" and row.name ~= STOCK[row.base] then
                        error(string.format("mod %d: the cleared %s is still named %q", number, each.identity, row.name), 0)
                    end
                    if row.name ~= want then
                        error(string.format("mod %d: the edit of %s does not hold: %s, wanted %q\n  edits: %s\n  the mod: %s\n  the saved: %s", number,
                            each.identity, row.name, want, show(edits), show(manifest), show(saved)), 0)
                    end
                    if each.added then
                        if row.base ~= each.base then
                            error(string.format("mod %d: the added %s has base %s, not %d", number, each.identity,
                                tostring(row.base), each.base), 0)
                        end
                        if entries_with_id(each.identity) ~= 1 then
                            error(string.format("mod %d: the added %s is %d entries of the saved list, not 1", number,
                                each.identity, entries_with_id(each.identity)), 0)
                        end
                    end
                else
                    edit_skipped = edit_skipped + 1
                    skip("every edit holds", "the edit's entry is gone")
                end
            end
        end
        count("every edit holds", edit_checked, edit_skipped)

        -- The screen is the saved file: every row before Save = after Save = the reopened one, each = the
        -- reference's. A locked (or refused) row is checked too: its note is the reference's, and its entry
        -- is in the saved file byte for byte.
        local saved_ref = reference_rows(saved)
        local screen_checked, screen_skipped = 0, 0
        for i, row in ipairs(start) do
            screen_checked = screen_checked + 1
            -- By row: an id two rows have is told apart by its place, and a removal before it moves it up.
            local b = find(before_save, row.identity, i)
            local a, r, ref = find(after, row.identity, i), find(reopened, row.identity, i), find(saved_ref, row.identity, i)
            if row.locked then
                -- A locked row keeps its note, and Save writes its entry as the file had it.
                if not row.note then
                    error(string.format("mod %d: the locked %s has no note\n  the mod: %s", number, row.identity,
                        show(manifest)), 0)
                end
                if row.refused and not row.note:find(row.refused, 1, true) then
                    error(string.format("mod %d: the refused %s notes %q, its refusal %q\n  the mod: %s", number,
                        row.identity, row.note, row.refused, show(manifest)), 0)
                end
                if not same_row(b, ref) then
                    error(string.format("mod %d: the locked %s is %s, the reference %s\n  the mod: %s", number,
                        row.identity, row_text(b), row_text(ref), show(manifest)), 0)
                end
                local entry = type(manifest.duelists) == "table" and manifest.duelists[i]
                local at
                for j, now in ipairs(saved.duelists or {}) do if now == entry then at = j end end
                if not at then
                    error(string.format("mod %d: the locked entry %d is gone from the saved list\n  the mod: %s", number,
                        i, show(manifest)), 0)
                elseif show(saved.duelists[at]) ~= show(entry) then
                    error(string.format("mod %d: the locked entry %d is changed by Save\n  was: %s\n  now: %s", number,
                        i, show(entry), show(saved.duelists[at])), 0)
                end
            elseif not (row_text(b) == row_text(a) and row_text(b) == row_text(r) and same_row(b, ref)) then
                error(string.format("mod %d: %s is %s before Save, %s after, %s reopened, the reference %s" ..
                    "\n  the mod: %s\n  the saved: %s", number, row.identity, row_text(b), row_text(a),
                    row_text(r), row_text(ref), show(manifest), show(saved)), 0)
            end
        end
        -- The rows added this run, by their place: a removal before them moves them up, so after Save
        -- each is found by its place, never by its id (which a removed add may have had too). The adds
        -- are the last rows of the saved project, in order.
        -- The adds are counted from the edits (a removal in the same mod is no add). They are the last
        -- rows of the project: their order is the adds' order.
        -- (an add removed before Save is dropped from the list: its edit says so)
        local adds = 0
        for _, each in ipairs(edits) do if each.added and not each.removed then adds = adds + 1 end end
        -- The adds are the last rows of before_save (they are appended after the file's, which only
        -- shrink), and the last of after: the k-th from the end is the k-th added, by its place.
        local added_ids = {}
        for _, each in ipairs(edits) do if each.added and not each.removed then added_ids[#added_ids + 1] = each.identity end end
        assert(#added_ids == adds, string.format("the adds: %d rows, %d edits", adds, #added_ids))
        for k = 1, adds do
            local row, at = before_save[#before_save - adds + k], #after - adds + k
            assert(row.identity == added_ids[k], string.format(
                "the added row %d from the end is %s, not the edit's %s (a removal in the same mod shifts it)",
                k, row.identity, added_ids[k]))
            screen_checked = screen_checked + 1
            local a, r, ref = find(after, row.identity, at), find(reopened, row.identity, at),
                find(saved_ref, row.identity, at)
            if not (row_text(row) == row_text(a) and row_text(row) == row_text(r) and same_row(row, ref)) then
                error(string.format("mod %d: the added %s is %s, %s after Save, %s reopened, the reference %s" ..
                    "\n  the saved: %s", number, row.identity, row_text(row), row_text(a), row_text(r),
                    row_text(ref), show(saved)), 0)
            end
        end
        count("the screen is the saved file", screen_checked, screen_skipped)

        -- The untouched entries: an entry no edit speaks for reads as the reference does before Save, and as
        -- it after Save and reopened -- whatever its row (locked, refused, or of an id another row has). Its
        -- place in the saved list is where its key ("f<place>") is in the projection: only a removal before
        -- it moves it, which is why the identity of an entry without an id is its place.
        local untouched_checked, untouched_skipped = 0, 0
        local at_of = {}
        for at, key in ipairs(keys_of_projection) do
            local place = key:match("^f(%d+)$")
            if place then at_of[tonumber(place)] = at end
        end
        for i, row in ipairs(start) do
            if edited_ids[row.identity] then
                untouched_skipped = untouched_skipped + 1
                skip("the untouched entries", "an edit touched the entry")
            else
                untouched_checked = untouched_checked + 1
                local ref = start_ref[i]
                if not same_row(row, ref) then
                    error(string.format("mod %d: the untouched %s is %s, the reference %s\n  the mod: %s" ..
                        "\n  the saved: %s", number, row.identity, row_text(row), row_text(ref),
                        show(manifest), show(saved)), 0)
                end
                local at = at_of[i]
                if not at then
                    error(string.format("mod %d: the untouched entry %d is gone from the saved list\n  the mod: %s",
                        number, i, show(manifest)), 0)
                end
                local now_ref = saved_ref[at]
                for _, now in ipairs({{"after Save", after[at]}, {"reopened", reopened[at]}}) do
                    if not same_row(now[2], now_ref) then
                        error(string.format("mod %d: the untouched %s is %s %s, the reference %s\n  the mod: %s" ..
                            "\n  the saved: %s", number, row.identity, row_text(now[2]), now[1], row_text(now_ref),
                            show(manifest), show(saved)), 0)
                    end
                end
            end
        end
        count("the untouched entries", untouched_checked, untouched_skipped)
        clears_all = clears_all + clears
    end
    print(string.format("editor duelist random: 300 mods, %d names taken away (set_duelist_name(id, nil))",
                        clears_all))
    print(string.format("editor duelist random: %d of 300 mods both remove and add in one Save", both))
    print("editor duelist random: 300 mods: the screen and the file agree with the game's reading")
    local names = {}
    for name in pairs(counts) do names[#names + 1] = name end
    table.sort(names)
    for _, name in ipairs(names) do
        print(string.format("editor duelist random: %s: %d checked, %d skipped", name, counts[name].checked,
                            counts[name].skipped))
        local reasons = {}
        for reason in pairs(counts[name].why) do reasons[#reasons + 1] = reason end
        table.sort(reasons)
        for _, reason in ipairs(reasons) do
            print(string.format("editor duelist random:   %d skipped: %s", counts[name].why[reason], reason))
        end
    end
end
