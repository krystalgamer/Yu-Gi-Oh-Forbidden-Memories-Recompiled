-- The Yamyi Mods (mod.json beside this file; notes/modding.md, "Yamyi Mods"), in three parts: card names coloured by how rare the
-- card is to win, the Library's table of who drops the card under the cursor, and a question before Circle leaves the menu wheel
-- for the title. It reaches into the game by the decompilation's names ("script_game" in mod.json).
assert(yfm.version >= 3, "this script needs a newer version of the game (script API 3)")
local game = yfm.game
local ARCHIVE = "DATA/WA_MRG.MRG"

local function on(key) return yfm.setting(key) ~= 0 end

-- What goes with save states and replays, so that one loaded in a new game goes on as it was. Read from yfm.state each time: a load
-- brings another table.
yfm.state = {
    cards = "", ramps = "",      -- the colours that are drawn, once they are read: a byte a card, 4 bytes for each ramp of ours
    painted = false, names = {}, -- "The colours on the screen", below
    menu_recent = 0,             -- the question's, at the end: with `prompt`, `presses` and `wheel_seen`
}

-- Bytes of the game's archive: all of them, or nil.
local function archive(at, size)
    local bytes = yfm.disc.read(ARCHIVE, at, size)
    return bytes and #bytes == size and bytes or nil
end

-- Pixels, 16 bits each, into the game's video memory, a few rows at a time: all scripts share 64 KiB of buffers.
local STAGE = 4096
local rect, stage = game.buffer(8), game.buffer(STAGE)
local function upload(x, y, w, h, pixels)
    local rows = math.min(h, STAGE // (w * 2))
    for top = 0, h - 1, rows do
        local count = math.min(rows, h - top)
        game.copy(rect, string.pack("<i2i2i2i2", x, y + top, w, count))
        game.copy(stage, pixels:sub(top * w * 2 + 1, (top + count) * w * 2))
        game.call("LoadImage", rect, stage)
    end
    game.call("DrawSync", 0)
end

---- What decides a card's colour: card_name_color.ini, in the player's own folder (mod-data/yamyi-mods) ----------------------
--
--   [cards]   pins one card outright, and wins over everything else
--   [tiers]   colours the rest by how rare the card is to win
--   neither   the card keeps the colour the game gives it
--
-- Rarity is the best chance any duelist gives the card: its weight out of 2048 in one of their three drop pools, times that
-- duelist's multiplier and that pool's. A generous duelist anywhere makes a card common, so a low score is rare.
local INI = "card_name_color.ini"
local POOLS = {"s_a_pow", "b_c_d", "s_a_tec"} -- as yfm.duelists.drops numbers them
local ONE = 1000                              -- multipliers are in thousandths, so that scores are whole numbers

local ready = false       -- everything below is read
local card_count = 0
local duelists = {}       -- their names, by number: the disc's, as a mod's have no table of their own there
local drops = {}          -- [card] = a list of duelist << 18 | pool << 16 | weight, by duelist and then pool
local colors = {}         -- [card] = the text colour, 0 to 7, as it is read
local ramps = {}          -- [colour] = {red, green, blue}, for one that the file builds
local own                 -- both as yfm.state has them, when they are read
local duelist_mult, pool_mult = {}, {}
local NO_COLOR = 255

local function score_of(duelist, pool, weight)
    return weight * duelist_mult[duelist] // ONE * pool_mult[pool] // ONE
end

-- Names are compared by their letters and digits alone: "Villager1" finds "Villager 1", "s_a_pow" finds "S/A-POW".
local function letters(text) return (text:gsub("[^%w]", ""):lower()) end
local function whole(text) return tonumber(text:match("^%s*([+-]?%d+)")) end

-- "1", "1.5", ".75" to thousandths; anything else is no weighting.
local function multiplier(text)
    local units, rest = text:match("^%+?(%d*)%.?(%d*)$")
    if not units or units .. rest == "" then return ONE end
    if (tonumber(units) or 0) >= 10 then return 10 * ONE end
    return (tonumber(units) or 0) * ONE + tonumber((rest .. "000"):sub(1, 3))
end

-- The work below is spread over frames: it stops here when this one has given enough.
local function breathe()
    if yfm.left() < 60000 then coroutine.yield() end
end

-- What a duelist's tier is in a new file, by number.
local START_TIERS = {}
for tier in ([[tutorial tutorial tutorial tutorial tutorial tutorial normal boss normal normal normal normal tough tough boss boss
    boss rookie normal normal tough tough tough tough tough tough tough tough tough tough boss boss boss boss boss superboss
    superboss superboss superboss]]):gmatch("%a+") do START_TIERS[#START_TIERS + 1] = tier end

local function new_ini()
    local out = {[[
# CARD NAME COLOR - tints each card's name by drop rarity.
# Edit and restart to apply. Delete this file to reset.

[tiers]
# A card gets the rarest tier whose threshold it does not exceed.
# Thresholds decide the order, not the tier names.
#
# threshold = best rarity score any duelist gives the card:
# weight (out of 2048) times the multipliers below.
# color = any name from [Colors], or a slot number.
# undroppable_color applies to cards no duelist drops at all.
undroppable_color     = magenta
legendary_threshold   = 2
legendary_color       = blue
ultra_rare_threshold  = 5
ultra_rare_color      = red
super_rare_threshold  = 7
super_rare_color      = orange
rare_threshold        = 11
rare_color            = yellow
uncommon_threshold    = 16
uncommon_color        = green
default_color         = white

[duelist_tier_multipliers]
# Name a duelist tier and give it a multiplier, applied to every
# card that tier's duelists can drop. "default" always exists.
default   = 1
tutorial  = 2
rookie    = 1.5
normal    = 1
tough     = 0.75
boss      = 0.5
superboss = 0.25

[duelist_tiers]
# DUELIST NAME = tier name (must be defined above). Blank,
# invalid or undefined tiers fall back to a multiplier of 1.
]]}
    for id, name in ipairs(duelists) do out[#out + 1] = name .. " = " .. (START_TIERS[id] or "normal") .. "\n" end
    out[#out + 1] = [[

[rank_multipliers]
# Multiplier for each rank band: s_a_pow, b_c_d, s_a_tec.
s_a_pow = 0.75
b_c_d   = 1
s_a_tec = 0.5

[Colors]
; name = slot, and optionally (red,green,blue) to build that slot.
; Slots 0-6 are the game's own and are shared with every other screen
; that prints text; slot 7 is empty in the stock game and free.
white = 0
yellow = 1
blue = 2
green = 3
grey = 4
orange = 5
red = 6
magenta = 7 (255,0,255)

[cards]
# NAME = color, or ID = color. Overrides the tier for that card.
# A name that matches no card is reported on the mods log channel.
# Ids survive a translation, which renames every card.
#
# Every card this build has is listed below, commented out.
]]
    for id = 1, card_count do
        local card = yfm.cards.get(id)
        if card and card.name ~= "" then out[#out + 1] = "#" .. card.name .. " = white\n" end
        breathe()
    end
    local text = table.concat(out)
    if yfm.save.write(INI, text) then
        yfm.log("card-name-color: wrote %s (%d cards, %d duelists)", INI, card_count, #duelists)
    else
        yfm.log("card-name-color: could not write %s", INI)
    end
    return text
end

-- The file's lines by section, in order: the sections may stand in any order, and some name what others define.
local function sections(text)
    local found, section = {}, {}
    for line in text:gmatch("[^\n]+") do
        line = line:match("^%s*(.-)%s*$")
        local first = line:sub(1, 1)
        if first == "[" then
            local name = line:match("^%[(.-)%]")
            if name then
                name = letters(name):gsub("^colours$", "colors")
                found[name] = found[name] or {}
                section = found[name]
            end
        elseif first ~= "#" and first ~= ";" then
            local key, value = line:match("^(.-)%s*=%s*(.*)$")
            if key and key ~= "" then section[#section + 1] = {key, value} end
        end
        breathe()
    end
    return function(name) return ipairs(found[name] or {}) end
end

local function read_ini(text)
    local lines = sections(text)
    local slots, tier_mult, tiers, tier_named, plain, undroppable = {}, {}, {}, {}, nil, nil
    -- "magenta = 7 (255,0,255)" names a slot and builds it; "white = 0" only names one that the game fills.
    for _, line in lines("colors") do
        local slot = whole(line[2])
        if slot and slot >= 0 and slot <= 7 then
            local name = letters(line[1])
            slots[name] = slots[name] or slot
            local r, g, b = line[2]:match("^[^(]*%(%s*(%d+)%s*,%s*(%d+)%s*,%s*(%d+)%s*%)")
            r, g, b = tonumber(r), tonumber(g), tonumber(b)
            if r and r <= 255 and g <= 255 and b <= 255 then ramps[slot] = {r, g, b} end
        end
    end
    local function color(value) -- by name, or by its slot's number
        local slot = value:match("^%d") and whole(value)
        if slot then return slot <= 7 and slot or nil end
        return value ~= "" and slots[letters(value)] or nil
    end
    for _, line in lines("duelisttiermultipliers") do
        local name = letters(line[1])
        tier_mult[name] = tier_mult[name] or multiplier(line[2])
    end
    local by_name = {}
    for id, name in ipairs(duelists) do
        duelist_mult[id] = tier_mult.default or ONE
        by_name[letters(name)] = by_name[letters(name)] or id
    end
    for _, line in lines("duelisttiers") do
        local id = by_name[letters(line[1])] or yfm.duelists.find(line[1]) -- one that a mod renamed, by the disc's name too
        if id then duelist_mult[id] = tier_mult[letters(line[2])] or ONE end
    end
    for pool in ipairs(POOLS) do pool_mult[pool] = ONE end
    for _, line in lines("rankmultipliers") do
        for pool, name in ipairs(POOLS) do
            if letters(line[1]) == letters(name) then pool_mult[pool] = multiplier(line[2]) end
        end
    end
    -- "rare_threshold" and "rare_color": a tier's name is whatever stands before, and means nothing.
    for _, line in lines("tiers") do
        local key, value = line[1]:lower():gsub("colour$", "color"), line[2]
        local name, what = key:match("^(.+)[^%w](%a+)$")
        if letters(key) == "defaultcolor" then plain = color(value)
        elseif letters(key) == "undroppablecolor" then undroppable = color(value)
        elseif what == "threshold" or what == "color" then
            local tier = tier_named[letters(name)]
            if not tier then
                tier = {}
                tier_named[letters(name)], tiers[#tiers + 1] = tier, tier
            end
            if what == "color" then tier.color = color(value) else tier.threshold = whole(value) or 0 end
        end
    end
    -- An id or a name, as mod.json's fusions and drops take them. A mistyped one looks like a card left alone: say so.
    for _, line in lines("cards") do
        local id, slot = line[1]:match("^[+-]?%d+$") and whole(line[1]) or yfm.cards.find(line[1]), color(line[2])
        if slot and id and id >= 1 and id <= card_count then colors[id] = slot
        elseif slot then yfm.log("card-name-color: no card called \"%s\"", line[1]) end
        breathe()
    end
    return tiers, plain, undroppable
end

local function read_everything()
    card_count = yfm.cards.count()
    for id = 1, card_count do drops[id] = {} end
    for id = 1, yfm.duelists.count() do
        local one = yfm.duelists.get(id)
        if not one or one.base ~= id then break end
        duelists[id] = one.name
    end
    for duelist in ipairs(duelists) do
        for pool in ipairs(POOLS) do
            for card, weight in pairs(yfm.duelists.drops(duelist, pool)) do
                local list = drops[card]
                if list then list[#list + 1] = duelist << 18 | pool << 16 | weight end
                breathe()
            end
        end
    end
    local tiers, plain, undroppable = read_ini(yfm.save.read(INI) or new_ini())
    for card = 1, card_count do
        if not colors[card] then
            local best, rarest = 0, nil
            for _, entry in ipairs(drops[card]) do
                best = math.max(best, score_of(entry >> 18, entry >> 16 & 3, entry & 0xFFFF))
            end
            for _, tier in ipairs(tiers) do
                if tier.color and tier.threshold and best <= tier.threshold and
                    (not rarest or tier.threshold < rarest.threshold) then rarest = tier end
            end
            -- A card that no duelist has cannot be won at all: a colour of its own, not the rarest tier's.
            if #drops[card] == 0 and undroppable then colors[card] = undroppable
            else colors[card] = rarest and rarest.color or plain end
        end
        breathe()
    end
    local cards, rows = {}, {}
    for card = 1, card_count do cards[card] = string.char(colors[card] or NO_COLOR) end
    for slot = 0, 7 do if ramps[slot] then rows[#rows + 1] = string.char(slot, table.unpack(ramps[slot])) end end
    own = {cards = table.concat(cards), ramps = table.concat(rows)}
    ready = true
    yfm.log("card-name-color: %d tiers over %d opponents", #tiers, #duelists)
end

---- The colours on the screen --------------------------------------------------------------------------------------------------
--
-- The game has eight text colours, a row of 16 shades each at (640, 232) of its video memory; the last is empty. One that the
-- file builds is the white row's shades in that colour, so it keeps the dark outline of every glyph.
local RAMP_X, RAMP_Y, RAMP_AT, RAMP_BYTES = 640, 232, 0xB61000, 32
local function each_ramp() return yfm.state.ramps:gmatch("(.)(.)(.)(.)") end
-- yfm.state.left: [slot] = true, the rows there that another file built and ours does not (use_own); nil for none

local function disc_row(slot) return archive(RAMP_AT + slot * RAMP_BYTES, RAMP_BYTES) end
local function row_back(slot)
    local row = disc_row(slot)
    if row then upload(RAMP_X, RAMP_Y + slot, 16, 1, row) end
end

-- Puts our rows there, once: whether they are.
local function paint()
    if yfm.state.painted or yfm.state.ramps == "" then return true end
    local bytes = archive(RAMP_AT, RAMP_BYTES)
    if not bytes then return false end
    local white = {string.unpack("<" .. ("I2"):rep(16), bytes)}
    for slot, r, g, b in each_ramp() do
        slot, r, g, b = slot:byte(), r:byte(), g:byte(), b:byte()
        local row = {}
        for i = 1, 16 do
            local light = white[i] & 31
            local shade = light * b // 255 << 10 | light * g // 255 << 5 | light * r // 255
            row[i] = string.pack("<I2", white[i] == 0 and 0 or shade == 0 and 0x8000 or shade) -- 0 is transparent, not black
        end
        upload(RAMP_X, RAMP_Y + slot, 16, 1, table.concat(row))
        if yfm.state.left then yfm.state.left[slot] = nil end
        yfm.log("card-name-color: slot %d = %d,%d,%d", slot, r, g, b)
    end
    yfm.state.painted = true
    return true
end

-- A card's name and its description are built by one text box, one after the other, in the box's colour. So the colour is
-- changed after the command that brings the name, and put back at the box's next.
local STREAM, COLOR = 0x58, 0x54 -- in DuelEffectChannel (src/ygo_types.h)
-- yfm.state.names: [the box, from the first] = the colour it had << 8 | ours

local function box_at(box) return box - game.address("gText_aChannels") end

local function name_over(at)
    local kept = yfm.state.names[at]
    if not kept then return end
    if game.read("gText_aChannels", "u8", at + COLOR) == kept & 0xFF then
        game.write("gText_aChannels", "u8", at + COLOR, kept >> 8)
    end
    yfm.state.names[at] = nil
end

game.hook("Text_ExpandSelectedCardInfo", function(original, box)
    local command = game.read(game.read(box, "pointer", game.read(box, "s8", STREAM) * 4), "u8")
    name_over(box_at(box))
    original(box)
    if not on("rarity_name_colors") or command & 0x30 ~= 0x20 then return end -- 0x20: a card's name
    local card = game.read("gDuel_wSelectedCardID", "s16")
    local color = card >= 1 and yfm.state.cards:byte(card) or NO_COLOR
    if color == NO_COLOR or not paint() then return end
    yfm.state.names[box_at(box)] = game.read(box, "u8", COLOR) << 8 | color
    game.write(box, "u8", COLOR, color)
end)

-- A box used again, or gone, without its description.
game.hook("DuelEffect_InitEntry", function(original, ...)
    local box = original(...)
    yfm.state.names[box_at(box)] = nil
    return box
end)
game.hook("TextBox_Destroy", function(original, box)
    name_over(box_at(box))
    original(box)
end)

local function unpaint()
    local state = yfm.state
    for at in pairs(state.names) do name_over(at) end
    if state.painted then for slot in each_ramp() do row_back(slot:byte()) end end
    if state.left then for slot in pairs(state.left) do row_back(slot) end end
    state.painted, state.left = false, nil
end

-- Each frame: the rows left of another file are the game's again once no box has a name in them. One that is empty on the disc
-- stays: the game writes nothing in it, and a name whose box is on its description by now would be gone.
local empty = {}
local function give_back()
    local left, used = yfm.state.left, {}
    if not left then return end
    for _, kept in pairs(yfm.state.names) do used[kept & 0xFF] = true end
    for slot in pairs(left) do
        if empty[slot] == nil then empty[slot] = (disc_row(slot) or ""):match("[^\0]") == nil end
        if not used[slot] and not empty[slot] then
            row_back(slot)
            left[slot] = nil
        end
    end
    if not next(left) then yfm.state.left = nil end
end

-- The colours that this game read are the ones drawn, also after a load: those of the state are the same unless the file or a mod
-- changed since, and stay until ours are read. The names on the screen stay in the rows they were drawn with: ours are painted
-- over the others at once, and one that ours does not build is left (give_back).
local function use_own()
    local state = yfm.state
    if not own or state.cards == own.cards and state.ramps == own.ramps then return end
    if not on("rarity_name_colors") then unpaint() end
    if state.painted then
        state.left = state.left or {}
        for slot in each_ramp() do state.left[slot:byte()] = true end
    end
    state.cards, state.ramps = own.cards, own.ramps
    if state.left then
        state.painted = false
        paint()
        give_back()
    end
end

---- The Library's table ---------------------------------------------------------------------------------------------------------
--
-- Who drops the card under the cursor of the Library's grid, how often, and what that scores: the score its colour came from.
-- A weight of w is that card's chance, w of 2048, once for each duel won at that rank.
local LIBRARY, ENTERED, GRID, SEEN = 4, 0x40, 1, 0x80 -- gMain_bActiveModeState's mode and flag, gLibrary_State's, a card's
local BY_WEIGHT, BY_SCORE, BY_DUELIST, BY_POOL = 0, 1, 2, 3
local POOL_NAMES = {"S/A POW", "B/C/D", "S/A TEC"}
local shown -- the table as it was built: card, sort, limit, name, total, and its rows

-- The card under the cursor, nil when the grid is not what is on or does not show the card yet.
local function cursor_card()
    local mode = game.read("gMain_bActiveModeState", "u8")
    if not on("drops") or mode & 0x1F ~= LIBRARY or mode & ENTERED == 0 or
        game.read("gLibrary_State", "u8") & 0xF ~= GRID then return nil end
    local state = game.address("gLibrary_State")
    local card = game.call("Library_GetGridCursorCardId", state)
    if card >= 1 and game.call("Library_GetCardFlags", state, card) & SEEN ~= 0 then return card end
end

local function build_table(card, sort, limit)
    local all, by = {}, sort == BY_SCORE and "score" or "weight"
    for _, entry in ipairs(drops[card]) do -- the best pool of each duelist
        local duelist, pool, weight = entry >> 18, entry >> 16 & 3, entry & 0xFFFF
        local row = {duelist = duelist, name = duelists[duelist], pool = pool, weight = weight}
        row.score = score_of(duelist, pool, weight)
        local last = all[#all]
        if not last or last.duelist ~= duelist then all[#all + 1] = row
        elseif row[by] > last[by] then all[#all] = row end
    end
    local total = #all
    -- The best few by the number, then those in the order that the column asks for.
    table.sort(all, function(a, b)
        if a[by] ~= b[by] then return a[by] > b[by] end
        return a.duelist < b.duelist
    end)
    for i = total, limit + 1, -1 do all[i] = nil end
    for i, row in ipairs(all) do row.place = i end
    local column = sort == BY_DUELIST and "name" or sort == BY_POOL and "pool"
    if column then
        table.sort(all, function(a, b)
            if a[column] ~= b[column] then return a[column] < b[column] end
            return a.place < b.place
        end)
    end
    local name = yfm.cards.get(card).name:gsub("[\xC2-\xFD][\x80-\xBF]*", "?") -- the overlay's text is ASCII
    return {card = card, sort = sort, limit = limit, name = name, total = total, rows = all}
end

local function library_frame()
    local card = ready and cursor_card()
    if not card or not drops[card] then return end
    local sort, limit = yfm.setting("drop_sort"), math.max(1, math.min(20, yfm.setting("drop_rows")))
    if sort < BY_WEIGHT or sort > BY_POOL then sort = BY_WEIGHT end -- a file edited by hand may say anything
    if shown and shown.card == card and shown.sort == sort and shown.limit == limit then return end
    shown = build_table(card, sort, limit)
end

-- Where the cursor moves: frame() came before it, and the picture would be without the panel until the next.
game.hook("Library_UpdateScreen", function(original)
    original()
    library_frame()
end)

local BACK, TITLE_BACK, BORDER, BEVEL, RULE, STRIPE = 0x0B0E13, 0x1B2430, 0x39424F, 0x55616F, 0x2A3240, 0xFFFFFF
local WHITE, NUMBER, HEAD, NAME, POOL, WEIGHT = 0xFFFFFF, 0x8FA0B4, 0x7E8A9A, 0xDCE3EB, 0x93A0B0, 0xB9C6D6
local SCORE, FOOT, NONE, ALPHA = 0x7FC9FF, 0x76818F, 0xE8A85C, 205

function overlay()
    if not shown or cursor_card() ~= shown.card then return end
    local draw = yfm.draw
    local width, height, scale = draw.size()
    local bar = draw.menu_height() -- the overlay goes under the port's menu bar
    while scale > 1 and (width < 520 * scale or height - bar < 140 * scale) do scale = scale - 1 end
    if width < 300 * scale or height - bar < 100 * scale then return end
    local function wide(text) return draw.text_width(text, scale) end

    local rows, with_score = shown.rows, on("show_score")
    local visible = math.max(0, math.min(#rows, (height - bar - 85 * scale) // (16 * scale)))
    local title, number = shown.name, "#" .. shown.card
    while title ~= "" and wide(title) > width - 90 * scale do title = title:sub(1, -2) end
    local more = shown.total - visible
    local footer = shown.total == 0 and "No duelist drops this card" or
        more > 0 and "and " .. more .. " more duelist" .. (more == 1 and "" or "s") or nil

    -- A column is as wide as its heading or its widest cell.
    local function column(heading, cell)
        local w = wide(heading)
        for i = 1, visible do w = math.max(w, wide(cell(rows[i]))) end
        return w
    end
    local function weight_text(row) return row.weight .. "/2048" end
    local name_w = column("DUELIST", function(row) return row.name end)
    local pool_w = column("RANK", function(row) return POOL_NAMES[row.pool] end)
    local weight_w = column("WEIGHT", weight_text)
    local score_w = column("SCORE", function(row) return tostring(row.score) end)
    local line, pad, gap, rule = 16 * scale, 9 * scale, 12 * scale, scale
    local body = visible > 0 and name_w + gap + pool_w + gap + weight_w + (with_score and gap + score_w or 0) or 0
    local w = math.max(body, wide(title) + gap + wide(number), footer and wide(footer) or 0) + pad * 2
    if w > width then return end
    local h = pad + line + (visible > 0 and rule + line + visible * line or 0) + (footer and rule + line or 0) + pad
    -- The panel's own corner, from the top left of the picture.
    local x = math.max(0, math.min(yfm.setting("drop_x") * scale, width - w))
    local y = math.max(bar, math.min(bar + yfm.setting("drop_y") * scale, height - h))

    draw.fill(x, y, w, h, BACK, ALPHA)
    draw.fill(x, y, w, line + pad, TITLE_BACK, ALPHA)
    draw.fill(x, y, w, rule, BEVEL)
    draw.fill(x, y + h - rule, w, rule, BORDER)
    draw.fill(x, y, rule, h, BORDER)
    draw.fill(x + w - rule, y, rule, h, BORDER)

    local at = y + pad
    local function left(text_x, text, color) draw.text(text_x, at + line // 2, text, color, scale) end
    local function right(text_x, text, color) left(text_x - wide(text), text, color) end
    left(x + pad, title, WHITE)
    right(x + w - pad, number, NUMBER)
    at = at + line

    if visible > 0 then
        local pool_x = x + pad + name_w + gap
        local weight_x = pool_x + pool_w + gap + weight_w
        local score_x = weight_x + gap + score_w
        local function head(sort) return shown.sort == sort and WHITE or HEAD end -- the column it is ordered by is lit
        draw.fill(x + rule, at, w - rule * 2, rule, RULE)
        at = at + rule
        left(x + pad, "DUELIST", head(BY_DUELIST))
        left(pool_x, "RANK", head(BY_POOL))
        right(weight_x, "WEIGHT", head(BY_WEIGHT))
        if with_score then right(score_x, "SCORE", head(BY_SCORE)) end
        at = at + line
        for i = 1, visible do
            local row = rows[i]
            if i % 2 == 0 then draw.fill(x + rule, at, w - rule * 2, line, STRIPE, 10) end
            left(x + pad, row.name, NAME)
            left(pool_x, POOL_NAMES[row.pool], POOL)
            right(weight_x, weight_text(row), WEIGHT)
            if with_score then right(score_x, tostring(row.score), SCORE) end
            at = at + line
        end
    end
    if footer then
        draw.fill(x + rule, at, w - rule * 2, rule, RULE)
        at = at + rule
        left(x + pad, footer, shown.total == 0 and NONE or FOOT)
    end
end

---- "RETURN TO TITLE?" --------------------------------------------------------------------------------------------------------
--
-- Circle on the menu wheel leaves for the title at once. The leave begins with a call of MainMenu_StartFrontendEntryTransition(1)
-- with gMainMenu_bBackRequested set: not made, and the flag cleared, nothing has begun, and the wheel stands where it was.
local CANCEL, CONFIRM, LEFT, RIGHT = 0x20, 0x40 | 0x80, 0x8000, 0x2000
local FIRST_MODE_ROW = 5 -- of gMain_bMenuID: the title's own menus have those before
local MOVE, BACK_SOUND, REFUSED = 6, 8, 9
local YES, NO = 0, 1

-- In yfm.state:
--   prompt       while it is up: `choice`, `wait` until the press that opened it is let go of, `framed` with the frame's art
--   presses      the frame's new presses, kept from the rest of the game while it is up
--   menu_recent  frames in which a leave is still the Circle that closed one of the port's own menus
--   wheel_seen   the wheel ran in this frame
local agreed = false -- the leave that begins now is the answer YES

-- The port's menus that the pad works in: "bar", or "save" and "decks", which stand before the game. Nil for none, and for the bar
-- with none of its menus down, which a phone shows over the picture: no press closes it.
local function port_menu()
    local menu, down = yfm.menu_open()
    return down and (menu == "bar" or menu == "save" or menu == "decks") and menu or nil
end

local function sound(id) game.call("SD_SEPlay", id, 0xFF, 0) end

-- The frame is the password screen's, from the player's disc: a sheet of 256 by 256 with 16 colours, then its palettes. It goes to
-- a page that is free on this screen, each time the prompt opens, as other screens use that page.
local SHEET_AT, SHEET_BYTES, EDGE_PALETTE, FIELD_PALETTE = 0xFAF800, 0x8000, 0x8200, 0x8220
local sheet

local function open_prompt()
    sheet = sheet or archive(SHEET_AT, FIELD_PALETTE + 32)
    if sheet then
        upload(832, 0, 64, 256, sheet:sub(1, SHEET_BYTES))
        upload(896, 448, 16, 1, sheet:sub(EDGE_PALETTE + 1, EDGE_PALETTE + 32))
        upload(912, 448, 16, 1, sheet:sub(FIELD_PALETTE + 1, FIELD_PALETTE + 32))
    end
    yfm.state.prompt = {choice = yfm.setting("default_answer") == YES and YES or NO, wait = true, framed = sheet ~= nil}
    -- A press that the game still holds back, as this frame is late, would come again as the answer.
    for _, held_back in ipairs {"gInput_dwDeferredPressed", "gInput_dwDeferredRepeat"} do
        game.write(held_back, "u32", 0, game.read(held_back, "u32") & ~CANCEL)
    end
    yfm.log("menu-back-confirm: asking, row %d", game.read("gMain_bMenuID", "u8"))
end

local function close_prompt(why)
    if yfm.state.prompt then yfm.log("menu-back-confirm: closed (%s)", why) end
    yfm.state.prompt = nil
end

game.hook("MainMenu_StartFrontendEntryTransition", function(original, mode)
    local leaving = mode == 1 and game.read("gMainMenu_bBackRequested", "u8") ~= 0 and
        game.read("gMain_bMenuID", "u8") >= FIRST_MODE_ROW
    if agreed or yfm.state.prompt or not leaving or not on("confirm_exit") then return original(mode) end
    game.write("gMainMenu_bBackRequested", "u8", 0, 0)
    if yfm.state.menu_recent == 0 and not port_menu() then open_prompt() end
end)

---- drawing it, with the game's own primitives and font

local primitive = game.buffer(40)
local function submit(depth, bytes)
    game.copy(primitive, bytes)
    game.call("GsSortPoly", primitive, game.read("gGraphics_apOrderingTables", "pointer", 4), depth) -- the wheel's own table
end

local function plain_quad(x, y, w, h, rgb, depth)
    submit(depth, string.pack("<I4BBBBi2i2i2i2i2i2i2i2", 0, rgb >> 16, rgb >> 8 & 0xFF, rgb & 0xFF, 0x28,
        x, y, x + w, y, x, y + h, x + w, y + h))
end

-- From (u, v) to (u2, v2) of a texture page, over x, y, w, h.
local function textured_quad(x, y, w, h, u, v, u2, v2, page, palette, depth)
    submit(depth, string.pack("<I4BBBB i2i2BBI2 i2i2BBI2 i2i2BBI2 i2i2BBI2", 0, 0x80, 0x80, 0x80, 0x2C,
        x, y, u, v, palette, x + w, y, u2, v, page, x, y + h, u, v2, 0, x + w, y + h, u2, v2, 0))
end
local function palette_at(x, y) return y << 6 | x >> 4 end

local EDGES, FIELD, BUTTONS = palette_at(896, 448), palette_at(912, 448), palette_at(512, 252)
local SHEET_PAGE, BUTTON_PAGE, FONT_PAGE = 13, 11, 10
local HD_TEXT = 0x8000 -- in the page's word: a letter, for Video > HD text

-- Letters of 8 by 12, 16 to a row, each as wide as its ink. "!" is the first, and "`" the 65th.
local GLYPH_WIDTHS = {5, 6, 8, 8, 8, 8, 5, 5, 6, 8, 8, 5, 8, 5, 7, 7, 7, 8, 8, 7, 7, 8, 8, 8, 8, 6, 6, 8, 8, 8, 8, 0,
    8, 8, 8, 8, 8, 8, 8, 8, 7, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 0, 0, 0, 0, 0, 0,
    6, 8, 8, 8, 8, 8, 7, 8, 8, 6, 7, 8, 6, 8, 8, 8, 8, 8, 8, 8, 7, 8, 8, 8, 8, 8, 8, 0, 0, 8, 8, 8}
local function glyph(byte)
    if byte >= 0x21 and byte <= 0x5A then return byte - 0x21 end
    if byte >= 0x60 and byte <= 0x7F then return byte - 0x20 end
end

-- Writes the text when it has a place, and says how wide it is.
local function write(text, x, y, tint, depth)
    local from = x or 0
    if tint and (tint < 0 or tint > 6) then tint = 0 end
    local at = from
    for _, byte in ipairs {text:byte(1, -1)} do
        local cell = glyph(byte)
        if cell and x then
            local u, v = cell % 16 * 8, cell // 16 * 12
            textured_quad(at, y, 8, 12, u, v, u + 8, v + 12, FONT_PAGE | HD_TEXT, palette_at(640, 232 + tint), depth)
        end
        at = at + (cell and GLYPH_WIDTHS[cell + 1] + 1 or 4)
    end
    return at - from
end
local function centred(text, middle, y, tint, depth) write(text, middle - write(text) // 2, y, tint, depth) end

local BOX_X, BOX_Y, BOX_W, BOX_H = 80, 82, 160, 76
local TEXT, PLATE, PANEL, FRAME = 8, 9, 10, 11 -- the depths, the nearest first

local function slice(x, y, w, h, u, v, sw, sh, page, palette, depth)
    textured_quad(x, y, w, h, u, v, u + sw - 1, v + sh - 1, page, palette, depth)
end

-- As the password screen puts it together: the field stretched, as its art is shaded from light to dark; the side edges tiled;
-- then the strips above and below, whose ends have the corners.
local function draw_box()
    if not yfm.state.prompt.framed then
        plain_quad(BOX_X - 3, BOX_Y - 3, BOX_W + 6, BOX_H + 6, 0xB9B0A0, FRAME)
        plain_quad(BOX_X, BOX_Y, BOX_W, BOX_H, 0x2A3A5E, PANEL)
        return
    end
    slice(BOX_X + 4, BOX_Y + 4, BOX_W - 8, BOX_H - 8, 16, 24, 112, 66, SHEET_PAGE, FIELD, FRAME + 1)
    local function edge(x, y, w, h, u, v) slice(x, y, w, h, u, v, w, h, SHEET_PAGE, EDGES, FRAME) end
    for y = 7, BOX_H - 8, 64 do
        local h = math.min(64, BOX_H - 7 - y)
        edge(BOX_X, BOX_Y + y, 8, h, 0, 24)
        edge(BOX_X + BOX_W - 8, BOX_Y + y, 8, h, 8, 24)
    end
    for _, strip in ipairs {{BOX_Y, 0}, {BOX_Y + BOX_H - 7, 9}} do
        local y, v = strip[1], strip[2]
        edge(BOX_X, y, 64, 7, 0, v)
        edge(BOX_X + BOX_W - 64, y, 64, 7, 64, v)
        edge(BOX_X + 64, y, BOX_W - 128, 7, 20, v)
    end
end

local function draw_prompt()
    draw_box()
    centred("RETURN TO TITLE?", BOX_X + BOX_W // 2, BOX_Y + 13, yfm.setting("tint_title"), TEXT)
    for i, text in ipairs {"YES", "NO"} do
        local choice = i - 1
        local middle, w = BOX_X + BOX_W // 4 + choice * (BOX_W // 2), write(text)
        local chosen = yfm.state.prompt.choice == choice
        if chosen then plain_quad(middle - w // 2 - 6, BOX_Y + 30, w + 12, 16, 0x44548A, PLATE) end
        centred(text, middle, BOX_Y + 32, chosen and yfm.setting("tint_chosen") or yfm.setting("tint_dimmed"), TEXT)
    end
    -- Each button, then what it does.
    local x, y = BOX_X + (BOX_W - (19 + write("OK") + 12 + 19 + write("CANCEL"))) // 2, BOX_Y + 52
    local function hint(u, text, tint)
        slice(x, y - 2, 16, 16, u, 128, 16, 16, BUTTON_PAGE, BUTTONS, TEXT)
        x = x + 19 + write(text, x + 19, y, tint, TEXT) + 12
    end
    hint(16, "OK", yfm.setting("tint_ok"))
    hint(64, "CANCEL", yfm.setting("tint_cancel"))
end

---- answering it

-- While it is up, new presses are its own: they are taken before anything else reads them.
game.hook("Input_UpdatePads", function(original)
    original()
    yfm.state.presses = nil
    if not yfm.state.prompt then return end
    yfm.state.presses = game.read("gInput_awPadPressed", "u16")
    game.write("gInput_awPadPressed", "u16", 0, 0)
    game.write("gInput_awPadRepeat", "u16", 0, 0)
end)

-- The answer, when there is one: true to leave.
local function answer(pressed, held)
    local prompt = yfm.state.prompt
    if port_menu() then
        prompt.wait = true -- the menu has the buttons, and the press that closes it is no answer either
    elseif prompt.wait then
        prompt.wait = (held | pressed) & CANCEL ~= 0
    else
        local choice = pressed & LEFT ~= 0 and YES or pressed & RIGHT ~= 0 and NO or prompt.choice
        if choice ~= prompt.choice then
            prompt.choice = choice
            sound(MOVE)
        end
        if pressed & (CANCEL | CONFIRM) == 0 then return false end
        local leave = pressed & CANCEL == 0 and choice == YES
        close_prompt(pressed & CANCEL ~= 0 and "circle" or "cross")
        if not leave then sound(REFUSED) end
        return leave
    end
    return false
end

local PADS = {"gInput_awPadPressed", "gInput_awPadHeld", "gInput_awPadRepeat"}
game.hook("MainMenu_UpdateFrontendMenu", function(original)
    local state, menu = yfm.state, port_menu()
    state.wheel_seen = true
    state.menu_recent = menu and 3 or math.max(0, state.menu_recent - 1)
    if menu == "save" or menu == "decks" or not on("confirm_exit") then close_prompt("port screen / setting off") end

    -- The wheel under it sees no buttons; the rest of the frame sees them again.
    local words, leave = {}, false
    if state.prompt then
        for i, name in ipairs(PADS) do words[i] = game.read(name, "u16") end
        leave = answer(state.presses or words[1], words[2])
        for _, name in ipairs(PADS) do game.write(name, "u16", 0, 0) end
    end
    local result = original()
    for i, word in ipairs(words) do game.write(PADS[i], "u16", 0, word) end

    if state.prompt then draw_prompt() end -- in the wheel's own frame, also when it has just opened in it
    if leave then
        sound(BACK_SOUND)
        game.write("gMainMenu_bBackRequested", "u8", 0, 1)
        agreed = true
        game.call("MainMenu_StartFrontendEntryTransition", 1)
        agreed = false
    end
    return result
end)

---- The script's callbacks ---------------------------------------------------------------------------------------------------

local work = coroutine.create(read_everything)
local wanted = false

function frame()
    if not (yfm.state.wheel_seen and on("confirm_exit")) then close_prompt("left the mode-select screen") end
    yfm.state.wheel_seen = false

    if not ready and (wanted or on("rarity_name_colors") or cursor_card()) then
        wanted = true
        local ran, why = coroutine.resume(work)
        if not ran then error(why, 0) end
        use_own()
    end
    if on("rarity_name_colors") then give_back() else unpaint() end
    library_frame()
end

function reset()
    shown = nil
    if not on("rarity_name_colors") then unpaint() end -- a state made with them on
    use_own()
end

function stop()
    close_prompt("unapplied")
    unpaint()
end
