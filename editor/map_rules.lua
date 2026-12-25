-- The campaign map of the mod open, as src/overlays/overworld/location_table.c has it: the sixteen places (0-9 the world
-- map's sites, 10-15 the town's), their camera, and the four exits of each. A list of places holds place n at n + 1. The
-- table comes twice on the disc, in the overworld package before Heishin's coup and in the one after it, and a change
-- is written to both with "data" patches (notes/modding.md). The disc's tables are `disc.before` and `disc.after`:
-- strings of COUNT * RECORD bytes, the table itself (0x11A8 bytes into its package).
local Map = {COUNT = 16, RECORD = 66, EXITS = 4, NO_EXIT = 16, TOWN_FIRST = 10}
Map.SECTOR = 2048
Map.ARCHIVE_FILE = "\\DATA\\WA_MRG.MRG;1"
Map.SCREEN = {320, 240}
Map.DIRECTIONS = {{"up", 0x1000}, {"right", 0x2000}, {"down", 0x4000}, {"left", 0x8000}}
Map.DIRECTION_BITS = 0xF000
Map.ARROWS = {"right", "down-left", "down", "down-right", "left", "up-left", "up", "up-right"}
Map.FLAG_CLEAR, Map.FLAG_ID = 0x8000, 0x7FF
-- The two packages, by the field of `disc` they are in and the sector of WA_MRG.MRG they start at.
Map.PACKAGES = {{"before", 8153}, {"after", 8311}}
Map.TABLE_OFFSET = 0x11A8
Map.GAP = 4 -- changes closer than this many bytes are one run

local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end
local function listed(items) return setmetatable(items, {__list = true}) end
local function ordered(names, t) return setmetatable(t, {__order = names}) end -- as the file is to have them
local function with(t, name, value)
    local meta, out, order = getmetatable(t) or {}, {}, {}
    for _, each in ipairs(meta.__order or {}) do order[#order + 1] = each end
    for key, each in pairs(t) do out[key] = each end
    if out[name] == nil and value ~= nil then order[#order + 1] = name end
    out[name] = value
    return setmetatable(out, {__order = order, __null = meta.__null, __again = meta.__again})
end
local function same(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return a == b end
    for key, value in pairs(a) do if not same(value, b[key]) then return false end end
    for key in pairs(b) do if a[key] == nil then return false end end
    return true
end

-- The table's first byte in the archive.
function Map.table_offset(sector) return sector * Map.SECTOR + Map.TABLE_OFFSET end

-- One 66-byte record: a head of a u16 and seven s16, two u8, then four exits of u16, s16, s16, u16 and four u8.
local HEAD = "<HhhhhhhhBB"
local EXIT = "<HhhHBBBB"
function Map.used(exit) return exit.destination ~= Map.NO_EXIT end
function Map.unpack(blob)
    local place = {exits = {}}
    local names = {"gate", "pitch", "heading", "distance", "target_x", "target_z", "marker_x", "marker_y", "confirm", "pad"}
    local head = {string.unpack(HEAD, blob, 1)}
    for i, name in ipairs(names) do place[name] = head[i] end
    for n = 1, Map.EXITS do
        local e = {string.unpack(EXIT, blob, 19 + (n - 1) * 12)}
        place.exits[n] = {condition = e[1], x = e[2], y = e[3], buttons = e[4], arrow = e[5], destination = e[6],
                          steps = e[7], pad = e[8]}
    end
    return place
end
function Map.pack(place)
    local out = {string.pack(HEAD, place.gate & 0xFFFF, place.pitch, place.heading, place.distance,
                             place.target_x, place.target_z, place.marker_x, place.marker_y,
                             place.confirm & 0xFF, place.pad & 0xFF)}
    for n = 1, Map.EXITS do
        local e = place.exits[n]
        out[#out + 1] = string.pack(EXIT, e.condition & 0xFFFF, e.x, e.y, e.buttons & 0xFFFF,
                                   e.arrow & 0xFF, e.destination & 0xFF, e.steps & 0xFF, e.pad & 0xFF)
    end
    return table.concat(out)
end

-- The sixteen places of a table's bytes, and back.
local function places_of(blob)
    local out = {}
    for i = 1, Map.COUNT do out[i] = Map.unpack(blob:sub((i - 1) * Map.RECORD + 1, i * Map.RECORD)) end
    return out
end

-- The patch runs that turn `old` into `new`, {{at =, bytes =}, ...}: the offset of each run from `base`, in
-- hexadecimal, and its bytes in capitals with a space between. Changes closer than Map.GAP bytes share a run.
function Map.runs(old, new, base)
    local out, i, n = {}, 1, #new
    while i <= n do
        if old:byte(i) == new:byte(i) then i = i + 1
        else
            local j = i + 1
            while j <= n do
                if old:byte(j) ~= new:byte(j) then j = j + 1
                else
                    local k = j
                    while k <= n and k - j < Map.GAP and old:byte(k) == new:byte(k) do k = k + 1 end
                    if k <= n and k - j < Map.GAP then j = k else break end
                end
            end
            local bytes = {}
            for at = i, j - 1 do bytes[#bytes + 1] = string.format("%02X", new:byte(at)) end
            local at = string.format("0x%X", base + i - 1)
            out[#out + 1] = ordered({"at", "bytes"}, {at = at, bytes = table.concat(bytes, " ")})
            i = j
        end
    end
    return out
end

-- A number as the file may write it (a number, or a text in decimals or with a "0x"), or nil.
local function number(value)
    if math.type(value) == "integer" then return value end
    if type(value) ~= "string" then return nil end
    local text = value:match("^%s*(.-)%s*$")
    local digits = text:match("^0[xX](%x+)$")
    if digits then return math.tointeger(tonumber(digits, 16)) end
    digits = text:match("^[+-]?%d+$")
    return digits and math.tointeger(tonumber(digits)) or nil
end
-- The bytes of a text of hex digits (spaces anywhere), or nil.
local function hex_bytes(value)
    if type(value) ~= "string" then return nil end
    local digits = value:gsub("%s", "")
    if #digits % 2 ~= 0 or digits:find("[^%x]") then return nil end
    local out = {}
    for at = 1, #digits, 2 do out[#out + 1] = string.char(tonumber(digits:sub(at, at + 1), 16)) end
    return #out > 0 and table.concat(out) or nil
end
-- Whether an entry of "data" is one of WA_MRG.MRG's.
local function is_wa(entry)
    local file = is_object(entry) and entry.file or nil
    if type(file) ~= "string" then return false end
    local name = file:gsub("/", "\\"):upper():gsub("^\\+", "")
    return name == "DATA\\WA_MRG.MRG;1" or name == "DATA\\WA_MRG.MRG"
end
local function ranges()
    local out = {}
    for _, package in ipairs(Map.PACKAGES) do
        local start = Map.table_offset(package[2])
        out[#out + 1] = {name = package[1], start = start, stop = start + Map.COUNT * Map.RECORD}
    end
    return out
end

-- The "data" list of a project, as a list (the file's, or a script's).
local function data_of(project)
    local value = project:member("data")
    return type(value) == "table" and not is_object(value) and value or nil
end

-- The mod's map: the disc's tables with the "data" patches of the two tables over them. `messages` says what it
-- could not take; the third value is "data" without the map's own runs, every other entry and run as it is and in its
-- place. A run that straddles a table's edge, and a "replace" of the archive, stay as written.
function Map.read(project, disc)
    local tables = {before = disc.before, after = disc.after}
    local data, kept, touched, messages = data_of(project), {}, {}, {}
    for _, entry in ipairs(data or {}) do
        local patch = is_object(entry) and entry.patch
        if not is_wa(entry) or type(patch) ~= "table" or is_object(patch) then
            if is_wa(entry) and entry.replace ~= nil then
                messages[#messages + 1] = "the mod replaces WA_MRG.MRG as a whole: the map shown is the disc's"
            end
            kept[#kept + 1] = entry
        else
            local rest = {}
            for _, run in ipairs(patch) do
                local at = is_object(run) and number(run.at) or nil
                local blob = is_object(run) and hex_bytes(run.bytes) or nil
                local home = nil
                if at and blob then
                    for _, r in ipairs(ranges()) do
                        if r.start <= at and at + #blob <= r.stop then home = r break end
                    end
                end
                if home then
                    local from = at - home.start + 1
                    tables[home.name] = tables[home.name]:sub(1, from - 1) .. blob ..
                                        tables[home.name]:sub(from + #blob)
                    touched[home.name] = true
                else
                    if at and blob then
                        for _, r in ipairs(ranges()) do
                            if at < r.stop and at + #blob > r.start then
                                messages[#messages + 1] =
                                    string.format("a patch at 0x%X crosses the edge of the map's table: kept as written", at)
                                break
                            end
                        end
                    end
                    rest[#rest + 1] = run
                end
            end
            if #rest == #patch then kept[#kept + 1] = entry -- none of it the map's
            elseif #rest > 0 then kept[#kept + 1] = with(entry, "patch", listed(rest))
            else
                -- An entry with more than its file and patch keeps them, with no patch left.
                local more = false
                for key in pairs(entry) do more = more or (key ~= "file" and key ~= "patch") end
                if more then kept[#kept + 1] = with(entry, "patch", listed({})) end
            end
        end
    end
    if next(touched) then
        if tables.before ~= tables.after then
            messages[#messages + 1] = "the mod's map differs between the two overworld packages (before and after " ..
                "the coup); the one before the coup is shown and both are written alike"
        end
        return places_of(tables[touched.before and "before" or "after"]), messages, kept
    end
    return places_of(disc.before), messages, kept
end

-- The map's part of "data": what the places make of the disc, or nil when they are the disc's.
function Map.patch(project, disc, places)
    local table_ = {}
    for i = 1, Map.COUNT do table_[i] = Map.pack(places[i]) end
    table_ = table.concat(table_)
    local patches = {}
    for _, package in ipairs(Map.PACKAGES) do
        local runs = Map.runs(disc[package[1]], table_, Map.table_offset(package[2]))
        for _, run in ipairs(runs) do patches[#patches + 1] = run end
    end
    return #patches > 0 and ordered({"file", "patch"}, {file = Map.ARCHIVE_FILE, patch = listed(patches)}) or nil
end

-- The "data" member with the map's patches at its end, a new entry of both packages. nil when nothing is left.
function Map.write(project, disc, places)
    local _, _, kept = Map.read(project, disc)
    kept[#kept + 1] = Map.patch(project, disc, places)
    return #kept > 0 and listed(kept) or nil
end

-- A condition as the record holds it: "always", or "set"/"clear" of a flag.
function Map.condition(value)
    if value == 0 then return "always", 0 end
    return (value & Map.FLAG_CLEAR ~= 0) and "clear" or "set", value & 0x7FFF
end
function Map.condition_value(kind, flag)
    if kind == "always" then return 0 end
    return (flag & 0x7FFF) | (kind == "clear" and Map.FLAG_CLEAR or 0)
end

function Map.put(project, disc, places)
    project:set_member("data", Map.write(project, disc, places))
end
function Map.set(project, disc, index, key, value)
    local places = (Map.read(project, disc))
    if not places[index] then return end
    places[index] = with(places[index], key, value)
    Map.put(project, disc, places)
end
function Map.set_exit(project, disc, index, n, key, value)
    local places = (Map.read(project, disc))
    local place = places[index]
    if not place or not place.exits[n] then return end
    local exits = {table.unpack(place.exits)}
    exits[n] = with(exits[n], key, value)
    places[index] = with(place, "exits", exits)
    Map.put(project, disc, places)
end
-- The place as the disc has it.
function Map.reset(project, disc, index)
    local places = (Map.read(project, disc))
    places[index] = places_of(disc.before)[index]
    Map.put(project, disc, places)
end
function Map.changed(project, disc, index, places)
    places = places or (Map.read(project, disc))
    return places[index] ~= nil and not same(places[index], places_of(disc.before)[index])
end

-- The places no way out of another place leads to (the story may still put the player there).
function Map.unreachable(places)
    local reached, out = {}, {}
    for index = 1, Map.COUNT do
        local place = places[index]
        if place then
            for _, e in ipairs(place.exits) do
                if e.destination < Map.COUNT and e.destination ~= index - 1 then
                    reached[e.destination] = true
                end
            end
            local to = place.confirm
            if to > 0 and to < Map.COUNT and to ~= index - 1 then reached[to] = true end
            if index - 1 >= Map.TOWN_FIRST then reached[0] = true end
        end
    end
    for i = 0, Map.COUNT - 1 do if not reached[i] then out[#out + 1] = i end end
    return out
end

-- What the game makes of a place, or nil: a list of {level =, text =}. The same cases and levels as the Python's
-- check, for one place.
function Map.problems(project, disc, index, places)
    places = places or (Map.read(project, disc))
    local place, out = places[index], {}
    if not place then return out end
    local function add(level, text) out[#out + 1] = {level = level, text = text} end
    -- One the changes cut off, itself changed or not.
    local own = places_of(disc.before)
    local function cut_off(all) for _, n in ipairs(Map.unreachable(all)) do if n == index - 1 then return true end end end
    if cut_off(places) and not cut_off(own) then
        add("warning", "no arrow, Confirm or Cancel of another place leads here any more")
    end
    if same(place, own[index]) then return out end
    if place.confirm >= Map.COUNT then
        add("error", string.format("Confirm leads to %d: there are only places 0-15", place.confirm))
    end
    local seen = {}
    for n, e in ipairs(place.exits) do
        if Map.used(e) then
            local what = "arrow " .. n
            if e.destination > Map.NO_EXIT then
                add("error", string.format("%s leads to %d: there are only places 0-15 (16 is none)", what, e.destination))
            else
                if e.steps == 0 then
                    add("error", what .. " takes 0 frames: the move divides by its length, so it must be 1 or more")
                end
                if e.destination == index - 1 then add("warning", what .. " leads back to this place") end
                local other = e.buttons & ~Map.DIRECTION_BITS & 0xFFFF
                if e.buttons & Map.DIRECTION_BITS == 0 then
                    add("warning", what .. " needs no direction: it is never taken")
                elseif other ~= 0 then
                    add("warning", string.format("%s also answers buttons that are not directions (0x%04X)", what, other))
                end
                if e.condition & 0x7800 ~= 0 then
                    add("warning", string.format("%s's flag %d is past 0x7FF: the game reads flag %d", what,
                                                 e.condition & 0x7FFF, e.condition & Map.FLAG_ID))
                end
                if not (0 <= e.x and e.x < Map.SCREEN[1] and 0 <= e.y and e.y < Map.SCREEN[2]) then
                    add("warning", string.format("%s's arrow at %d,%d is off the screen", what, e.x, e.y))
                end
                if e.arrow >= #Map.ARROWS then
                    add("warning", string.format("%s's arrow picture %d is not one of the eight the map has", what, e.arrow))
                end
                for _, was in ipairs(seen) do
                    local m, o = was[1], was[2]
                    if o.buttons & e.buttons & Map.DIRECTION_BITS ~= 0 and
                        (o.condition == 0 or o.condition == e.condition) then
                        add("warning", string.format("%s is never taken while arrow %d is: the game takes the first " ..
                                                     "arrow whose direction is held", what, m))
                        break
                    end
                end
                seen[#seen + 1] = {n, e}
            end
        end
    end
    if index - 1 >= Map.TOWN_FIRST and not (0 <= place.marker_x and place.marker_x < Map.SCREEN[1] and
                                       0 <= place.marker_y and place.marker_y < Map.SCREEN[2]) then
        add("warning", string.format("the marker at %d,%d is off the screen", place.marker_x, place.marker_y))
    end
    return out
end

return Map
