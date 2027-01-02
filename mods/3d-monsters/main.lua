-- 3D Monsters, which comes with the game: the face-up monsters of the duel's field stand on their cards, as the models of
-- the 3D battle or as cutouts of their art. When one attacks another they can fight on the field, on the big cards, or both.
-- Each fights with the attack of the Guardian Star its card was put down with, as in the 3D battle.
-- The models are yfm.model's; where the monsters stand, and holding the battle while they fight, needs the game itself
-- ("script_game" in mod.json), by the decompilation's names. For a first look at yfm.model read lua-companion: this is a whole mod.
-- The settings test, battle_test, battle_test_step, attack_test, attack_drift, fight_reach, fight_turn and fight_zoom are for
-- measuring and are not in the Mods window: set them in the settings file.
assert(yfm.version >= 4, "this script needs a newer version of the game (script API 4)")
local game, model, set = yfm.game, yfm.model, yfm.setting
local read, write, call = game.read, game.write, game.call

---- Numbers ----------------------------------------------------------------------------------------------------------------------

local ONE = 4096 -- the whole of a size or a share, and a whole turn
local QUARTER, HALF = ONE // 4, ONE // 2

-- Whole numbers throughout, cut towards 0 as the game does it: they are the same on every system, where a float's last bit is not.
local function div(a, b)
    local q = a // b
    if q < 0 and q * b ~= a then return q + 1 end
    return q
end
local function part(value, share) return div(value * share, ONE) end
local function within(value, low, high) return value < low and low or value > high and high or value end
local function root(value) -- the whole part of its square root
    local r = math.floor(math.sqrt(value))
    while r * r > value do r = r - 1 end
    while (r + 1) * (r + 1) <= value do r = r + 1 end
    return r
end
local function eased(p) return ONE - part(ONE - p, ONE - p) end           -- fast, then settling
local function smooth(p) return part(part(p, p), 3 * ONE - 2 * p) end     -- slow, fast, slow
local function percent(key) return within(set(key), 0, 100) end

---- The duel, in the game's memory -----------------------------------------------------------------------------------------------

local RECORDS, RECORD = game.address("gDuel_aCardRecords"), 0x1C -- the cards of the field: src/game/duel_card.h
local ID, FLAGS, SCREEN_Y, MODIFIER, DEFENSE_MODIFIER = 0xC, 0x16, 0xA, 0x12, 0x1A
local OCCUPIED, USED, FACE_DOWN, DEFENDING, FLAT, STAR_2 = 0x8000, 0x4000, 0x1000, 0x800, 0x400, 0x200
local COLOR, DEPTH, Y, INDEX = 0xC, 0x14, 0x32, 0x6A -- of what shows a card: src/game/display_object.h
local GROUND, STATS = game.address("gDuel_aCardSlotGroundPositions"), game.address("gDuel_adwCardStats")
local VIEW, SLOTS = game.address("gViewState_Current"), game.address("gDisplayObject_apWorkSlots")
local DISTANCE, ANGLE, PITCH, AIM_X, AIM_Y, AIM_Z = 0, 2, 4, 0x1C, 0x20, 0x24 -- of the camera
local STEP, SCENE = game.address("gDuel_bSceneSubStep"), game.address("gDuel_wSceneStateFlags")
local BATTLE = 9 -- the scene of an attack; its steps:
local PRESENT, RESOLVE, TO_ARENA, EXCHANGE, DESTROY, OUTRO = 2, 3, 5, 7, 10, 11

local function record(index) return RECORDS + index * RECORD end
local function zone_record(side, zone) return 15 * side + 4 + zone end -- zone 1 to 5
local function ground(index) return read(GROUND, "s16", index * 4), read(GROUND, "s16", index * 4 + 2) end
-- An attack's cards: 0 and 1 the attacker's and the defender's, lifted from the field, 2 and 3 the big ones made of them. 0: none.
local function slot(n) return read(SLOTS, "pointer", n * 4) end
local function in_battle() return read(SCENE, "u16") & 0xF == BATTLE end
local function table_offset(n) return read(read("gGraphics_apOrderingTables", "pointer", n * 4), "s32", 8) end
-- Which of its two Guardian Stars, 1 or 2, a card was put down with, by its flags: each has an attack of its own, and the 3D battle
-- plays that one. Whether the card is in defense has no say in it.
local function star_of(flags) return flags & STAR_2 ~= 0 and 2 or 1 end
local function is_monster(id) return id > 0 and read(STATS, "u32", id * 4 - 4) >> 26 & 31 < 20 end
local function seen_across() return model.field() and read(VIEW, "s16", PITCH) < set("pitch") end
local function lift() return set("lift") end

---- The monsters' models ---------------------------------------------------------------------------------------------------------

local PLACES = 12                       -- all the models a script has: ten zones, and two that fight
local MIDDLING = 110                    -- pixels a middling monster is high at size ONE, in the middle of the field
local SMALLEST, LARGEST = 0x100, 0x1800
local WIDE = {[458] = ONE * 3 // 5}     -- Kaminari Attack: its arms reach far out over its card
local REST, WITHSTAND, HIT, GUARD = 1, 5, 6, 8 -- rows of a model

-- What goes with a save state: the monsters by place (`false` for none), of each zone its summon, and `camera`, the duel's own
-- while a fight has moved it.
yfm.state = {frame = 0, art_frame = 0, outro = -1, monsters = {}, summons = {}}
for i = 1, PLACES do yfm.state.monsters[i] = false end
for i = 1, 10 do yfm.state.summons[i] = {card = 0, landed = false, y = 0, settled = 0, elapsed = 0} end

local function attack_row(m) return (select(5, model.at(m.model))) end

local function forget(place)
    local m = yfm.state.monsters[place]
    if m then model.free(m.model) end
    yfm.state.monsters[place] = false
end

-- `view` can be drawn in now.
local function begin(view) return model.project(view, 0, 0, 0) ~= nil end

local function pose(view, x, y, z, yaw, scale)
    return {view = view, x = x, y = y, z = z, yaw = yaw, scale = scale, nearer = set("depth"), leave_out = true}
end

local function size_body(m)
    m.x, m.y, m.z = part(m.raw_x, m.scale), part(m.raw_y, m.scale), part(m.raw_z, m.scale)
end

-- The size a monster is drawn at, found once: it is measured until it is "pixels" high in the middle of the field, and drawn at the
-- square root of that against a middling one. So a dragon still towers over Sangan, and neither is a speck or covers the field.
local function fit(m, view)
    local target, height = set("pixels"), 0
    local x, _, z, feet = model.body(m.model)
    m.raw_x, m.raw_y, m.raw_z = x, feet, z -- where its body and its feet are from its origin
    m.scale, m.natural = ONE // 2, MIDDLING
    for _ = 1, 5 do
        size_body(m)
        local _, top, _, bottom = model.bounds(m.model, pose(view, -m.x, -m.y, -m.z, 0, m.scale))
        height = top and bottom - top or 0
        if height <= 0 then break end
        local wanted = m.scale * target // height
        if wanted > m.scale * 15 // 16 and wanted < m.scale * 17 // 16 then break end
        m.scale = within(wanted, SMALLEST, LARGEST)
    end
    if height > 0 then
        m.natural = target * ONE // m.scale
        m.scale = within(root(target * ONE * m.scale // MIDDLING), SMALLEST, LARGEST)
    end
    m.scale = part(part(m.scale, WIDE[m.shape] or ONE), set("scale"))
    size_body(m)
    yfm.log("card %d fits %d pixels at %d/4096, body at %d,%d,%d", m.card, height, m.scale, m.x, m.y, m.z)
end

-- Those whose model did not load, and the frame they are asked for again in, a second later: asking counts as much as loading.
local refused = {}
local AGAIN = 60

-- The monster of a card, loaded in the place of the one drawn longest ago when none is free. Cards that stand as the same model
-- (`shape`) share one. `tag` keeps those that fight apart from the ones that stand on the field.
local function acquire(card, star, tag, view)
    local state, shape, place = yfm.state, call("Cards_ModelId", card), nil
    for i, m in ipairs(state.monsters) do
        if m and m.shape == shape and m.star == star and m.tag == tag then
            m.used = state.frame
            return m
        end
    end
    for i, m in ipairs(state.monsters) do
        if not m then
            place = i
            break
        end
        if not place or m.used < state.monsters[place].used then place = i end
    end
    local key = shape * 16 + tag * 2 + star - 1
    if refused[key] and state.frame < refused[key] then return nil end
    if yfm.left() < 20000 then return nil end -- loading it counts as 12,000, and it is measured: in the next frame then
    forget(place)
    local number = model.load(card, star)
    if not number then
        refused[key] = state.frame + AGAIN
        return nil
    end
    refused[key] = nil
    local m = {model = number, card = card, shape = shape, star = star, tag = tag, used = state.frame}
    state.monsters[place] = m
    fit(m, view)
    return m
end

---- On the field, and the summon -------------------------------------------------------------------------------------------------

local SEEDLING = ONE // 5 -- the share of its size a monster grows from
local FLASH = 8           -- frames its card flashes, before it is gone
local SETTLED = 3         -- frames a card that comes down has to hold its height

local function summoning() return set("summon") ~= 0 and set("style") == 0 end

-- How much of it there is, how faded, and how high over its card, at `p` of its way out of the card.
local function growing(p)
    local grown = eased(p)
    return SEEDLING + part(ONE - SEEDLING, grown), 255 - part(255, p), part(lift(), grown)
end

-- One drawn from here on has its card on the field: whether it has come down. Loaded meanwhile, so that landing costs nothing.
local function landed(summon, object)
    if summon.landed then return true end
    local y = object ~= 0 and read(object, "s16", Y) or 0
    summon.settled = y == summon.y and summon.settled + 1 or 0
    summon.y = y
    summon.landed = object == 0 or summon.settled >= SETTLED
    return summon.landed
end

-- Who stands on this zone in this frame, or nil.
local function standing(side, zone, overhead)
    local index, summon = zone_record(side, zone), yfm.state.summons[side * 5 + zone]
    local card, test = record(index), set("test")
    local id, flags, object = read(card, "s16", ID), read(card, "u16", FLAGS), read(card, "pointer")
    if test ~= 0 then
        id = test + (zone - 1) * 2 + side -- a field full of different monsters, to measure
    elseif flags & (OCCUPIED | FACE_DOWN) ~= OCCUPIED or not is_monster(id) then
        summon.card = 0
        return nil
    end
    local own = read(card, "s16", ID)
    if summon.card ~= own then -- put down, turned up or replaced
        summon.card, summon.landed, summon.settled, summon.elapsed = own, false, 0, 0
        summon.y = object ~= 0 and read(object, "s16", Y) or 0
    end
    local flat = overhead and flags & FLAT ~= 0
    -- Seen from above, the cards slide under the panel at the foot of the screen: a monster would stick out over it.
    if flat and read(card, "s16", SCREEN_Y) + 0x26 > 0xAC then return nil end
    local m = acquire(id, star_of(flags), 0, "field")
    if not m or summoning() and not landed(summon, object) then return nil end
    local x, z = ground(index)
    return {m = m, summon = summon, x = x, z = z, yaw = side == 0 and HALF or 0, -- each faces the other side, whoever's turn it is
        depth = flat and object ~= 0 and math.max(0, read(object, "u16", DEPTH) - table_offset(2) - 2) or nil}
end

local function draw_standing(one, share, height)
    local m, summon, fade, lifted = one.m, one.summon, 0, lift()
    local frames, size = within(set("summon_frames"), 1, 240), ONE
    if summoning() and summon.elapsed < frames then size, fade, lifted = growing(summon.elapsed * ONE // frames) end
    size, lifted = part(size, share), part(lifted, share)
    local side = one.yaw == HALF and 1 or -1 -- its body is turned with it
    local where = pose("field", one.x + side * part(m.x, size), -part(part(m.y, size), height) - lifted,
        one.z + side * part(m.z, size), one.yaw, part(m.scale, size))
    where.height, where.fade, where.depth = height, fade, one.depth
    model.draw(m.model, where)
    m.used = yfm.state.frame
    if summon.elapsed < 0xFFFF then summon.elapsed = summon.elapsed + 1 end
end

-- From above the camera is much nearer: they shrink as it rises, to stay over their cards, and lose height, or they would lean out.
local function overhead_size()
    local from, pitch = set("pitch"), read(VIEW, "s16", PITCH)
    local up = pitch <= from and 0 or pitch >= QUARTER and ONE or (pitch - from) * ONE // (QUARTER - from)
    return ONE - part(ONE - within(set("board_size"), 10, 100) * ONE // 100, up), ONE - part(ONE // 2, up)
end

-- The card under a summoned monster: it flashes, and is not drawn while the monster stands on it.
local function draw_card(original, card, ...)
    local index = (card - RECORDS) // RECORD
    local side, zone = index // 15, index % 15 - 4
    local summon = zone >= 1 and zone <= 5 and yfm.state.summons[side * 5 + zone]
    if summon and summon.landed and summon.card ~= 0 and summon.card == read(card, "s16", ID) and
        read(card, "u16", FLAGS) & (OCCUPIED | FACE_DOWN) == OCCUPIED and summoning() and seen_across() then
        local object = read(card, "pointer")
        if summon.elapsed >= FLASH then return end
        if object ~= 0 then
            local kept = read(object, "u32", COLOR)
            write(object, "u32", COLOR, kept & 0xFF000000 | (0x80 + 0x7F * (summon.elapsed + 1) // FLASH) * 0x010101)
            original(card, ...)
            write(object, "u32", COLOR, kept)
            return
        end
    end
    original(card, ...)
end

---- The fighters' sounds ---------------------------------------------------------------------------------------------------------

-- A model's record has the sounds the 3D battle plays: a bank of 32 notes, and their samples as the PlayStation has them. They are
-- unpacked here, a part each frame from the start of the fight on, those that may be heard first before the others: one that is due
-- before it is ready plays as soon as it is. The voices are clips of the disc, which the game plays.
local BANK, SECTOR, BLOCK, RATE = 224, 2048, 16, 44100
local WORK = 60000 -- instructions a frame
local LONGEST = 12 -- seconds of a sound: making more would take too much of a frame's. The disc's longest has 8
local FILTERS = {[0] = {0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}}
local LOW, HIGH = {}, {} -- by a block's shift: a byte's two samples of four bits
for shift = 0, 12 do
    local low, high = {}, {}
    for byte = 0, 255 do
        low[byte] = ((byte & 15) - (byte & 8) * 2) * (ONE >> shift)
        high[byte] = ((byte >> 4) - (byte >> 4 & 8) * 2) * (ONE >> shift)
    end
    LOW[shift], HIGH[shift] = low, high
end
local voices, unpacking, may_stop = {}, nil, 0
local function breathe(cost) if yfm.left() - (cost or 0) < may_stop then coroutine.yield() end end

-- Samples a second of a note, from the sound driver's own table of pitches: 1536 steps an octave from its note 0x3C00.
local function note_rate(pitch)
    local steps = ((pitch >> 8) - 0x3C) * 128 + (pitch & 0xFF)
    local octave, rest = steps // 1536, steps % 1536
    local base, low, high = (octave >= 0 and ONE << octave or ONE >> -octave) & 0xFFFF, ONE, 0x103B
    for _ = 1, rest // 32 do low, high = high, high * 0x103B >> 12 end
    local value = (base * low + (base * (high - low) >> 5) * (rest % 32)) >> 12
    return RATE * math.min(value, 0x3FFF) // ONE
end

-- The samples from `at` on, cut at `most` with a short fade.
local function unpack_samples(data, at, most, rate)
    local out, block, count, s1, s2, pack = {}, {}, 0, 0, 0, "<" .. ("i2"):rep(28)
    while at + BLOCK <= #data and count <= most do
        local head, flags = data:byte(at + 1, at + 2)
        local shift, filter = head & 15, FILTERS[math.min(head >> 4 & 7, 4)]
        shift = shift > 12 and 9 or shift
        local low, high, k1, k2 = LOW[shift], HIGH[shift], filter[1], filter[2]
        for i, byte in ipairs({data:byte(at + 3, at + BLOCK)}) do -- each sample from the two before it
            s2 = low[byte] + (s1 * k1 + s2 * k2 + 32) // 64
            if s2 > 32767 then s2 = 32767 elseif s2 < -32768 then s2 = -32768 end
            s1 = high[byte] + (s2 * k1 + s1 * k2 + 32) // 64
            if s1 > 32767 then s1 = 32767 elseif s1 < -32768 then s1 = -32768 end
            block[2 * i - 1], block[2 * i] = s2, s1
        end
        out[#out + 1], count, at = pack:pack(table.unpack(block)), count + 28, at + BLOCK
        if flags & 1 ~= 0 then break end -- the end of the sample
        breathe()
    end
    local text = table.concat(out)
    if count <= most then return text end
    breathe()
    local fade, tail = math.min(rate // 200, most), {}
    for i = 0, fade - 1 do
        tail[i + 1] = ("<i2"):pack(div(("<i2"):unpack(text, (most - fade + i) * 2 + 1) * (fade - i), fade))
    end
    return text:sub(1, (most - fade) * 2) .. table.concat(tail)
end

local function play_note(note) yfm.sound.play(note.sound, math.min(note.volume * 2, 255), 0) end

-- A model's bank, read once: a frame has room for one such read, not for two. "" when it cannot be read.
local function bank_of(voice)
    if not voice.bank then
        breathe(35000)
        voice.bank = model.record(voice.model, BANK, 51) or ""
    end
    return voice.bank
end

local function unpack_note(note)
    local bank, j = bank_of(note.voice), note.number
    if #bank > SECTOR and j < ("<i4"):unpack(bank) and ("<I2"):unpack(bank, 9 + j * 2) ~= 0xFFFF then
        local volume, timer, pitch, place = ("<BBxxI2I2"):unpack(bank, 0x1A1 + j * 8)
        local rate = note_rate(pitch)
        if rate >= 1000 then -- the least that yfm.sound.new takes; the disc's are all above
            local most = timer > 0 and timer * 4 * rate // 60 or math.maxinteger
            local samples = unpack_samples(bank, SECTOR + place * BLOCK, most, rate)
            breathe(#samples * RATE // rate // 8) -- what making it counts as: in a frame of its own if that is much
            if samples ~= "" and #samples < rate * 2 * LONGEST then note.sound = yfm.sound.new(rate, 1, samples) end
            note.volume = volume
        end
    end
    note.waits = false
    if note.sound and note.late then play_note(note) end
    breathe()
end

local function release_sounds()
    for _, voice in pairs(voices) do
        for _, note in pairs(voice.notes) do if note.sound then yfm.sound.free(note.sound) end end
    end
    voices, unpacking = {}, nil
end

-- What the fighters' rows of a fight sound like, the first that may be heard first.
local function load_sounds(fighters)
    local queue = {}
    release_sounds()
    if set("sounds") == 0 then return end
    for side = 0, 1 do
        local m = fighters[side]
        if m then
            local voice, attack = {model = m.model, sounds = model.sounds(m.model), notes = {}, last = 0}, attack_row(m)
            voices[side] = voice
            for _, cue in ipairs(voice.sounds) do
                local j, row = cue.note & 31, cue.row
                local fights = row == attack or row == WITHSTAND or row == HIT or row == GUARD
                if fights and not cue.voice and not voice.notes[j] then
                    local note = {voice = voice, number = j, waits = true}
                    -- The attacker's blow first, then the reactions, then a blow back.
                    note.turn = (row == attack and side * 2 or 1) * 10000 + cue.when
                    voice.notes[j], queue[#queue + 1] = note, note
                end
            end
        end
    end
    table.sort(queue, function(a, b) return a.turn < b.turn end)
    unpacking = coroutine.create(function() for _, note in ipairs(queue) do unpack_note(note) end end)
end

local function unpack_sounds()
    if not unpacking then return end
    may_stop = yfm.left() - WORK
    local well, why = coroutine.resume(unpacking)
    if not well then error(why, 0) end
    if coroutine.status(unpacking) == "dead" then unpacking = nil end
end

local function play_span(voice, row, from, to, first)
    for _, cue in ipairs(voice.sounds) do
        if cue.row == row then
            local due, note = cue.when >= from and cue.when < to, voice.notes[cue.note & 31]
            if cue.voice then
                if first then call("SD_EnqueueCdSeek", 0x8000 | cue.note) end
                if due then
                    call("SD_SEPlay", 0x8000 | cue.note, 0xFF, 0)
                    yfm.log("sound: row %d, XA 0x%X at %g", row, 0x8000 | cue.note, cue.when)
                end
            elseif due and note and (note.sound or note.waits) then
                if note.sound then play_note(note) else note.late = true end
                yfm.log("sound: row %d, note %d at %g%s", row, cue.note & 31, cue.when, note.late and ", late" or "")
            end
        end
    end
end

-- Once a frame, before a fighter is drawn: what its row has passed since the last time.
local function follow_sounds(side, m, playing)
    local voice = voices[side]
    if not voice then return end
    local row, now, length = model.at(m.model)
    if row ~= playing then voice.row = nil return end
    local first = voice.row ~= row
    local from = first and 0 or voice.last
    voice.row, voice.last = row, now
    if now >= from then return play_span(voice, row, from, now, first) end
    play_span(voice, row, from, length) -- it came round
    play_span(voice, row, 0, now)
end

---- The fight, on the field or on the big cards ----------------------------------------------------------------------------------

-- The attacker plays its attack; as the blow lands the defender reacts, or strikes back at a weaker one, as in the 3D battle.
-- Meanwhile the battle waits (update_battle), and shows its damage after the last blow.
local ON_CARDS, ON_FIELD = 1, 2 -- the setting "attack", a bit each
local LIMIT = 1200              -- the most frames the battle waits, at the speed that "attack_speed" begins with
local FIELD_TAG = 3             -- a fighter's `tag` is its side + 1 on the cards, + 3 on the field
local fight                     -- the fight that is on, by new_fight; by side: 0 the attacker, 1 the defender
local called                    -- models or sounds were loaded for one
local OUTCOMES = {"destroyed", "blocked", "counter", "tie"} -- and "direct"

-- A slower fight is waited for longer, or it would be cut short, and shown again on the big cards, for being slow only. It goes by
-- the slowest that this one has been: a row goes on at the speed that it began at.
local function patience(frames)
    fight.pace = math.min(fight.pace, within(set("attack_speed"), 25, 200))
    return frames * 200 // fight.pace
end

local function new_fight(stage)
    return {
        stage = stage,           -- "cards" or "field"
        phase = "first",         -- whose blow is on: "first" the attacker's, "counter" the defender's, then "over"
        outcome = nil,           -- one of OUTCOMES, or "direct"
        landed = false,          -- the blow of this phase has landed
        frames = 0,              -- since it began
        holding = false,         -- the battle waits for it
        held = 0,                -- the calls that it has waited for
        pace = 200,              -- the slowest "attack_speed" that it has had, or 200 (patience)
        effect = nil,            -- the attacker's model while its effects are on
        -- By side:
        row = {}, want = {},     -- the row it plays, nil at rest; the one to start in the next frame
        last = {},               -- how far the row was in the last frame
        rest = {},               -- where its body was as the fight began: x, y, z
        still = {},              -- destroyed: it lies at the end of its row
        -- On the field only:
        record = {},             -- its card's place among the field's records; none in a fight that is not played
        x = {}, z = {},          -- its zone; of a direct attack's defender the one across
        yaw = {},                -- facing the other
        gap = 0,                 -- how far apart the two stand as the attacker strikes
        strike_x = 0, strike_z = 0, -- where it strikes from
        at_x = 0, at_z = 0,      -- where it is now
        back = 0, closing = 0,   -- frames of its way home, and of the camera's
        camera = nil,            -- the duel's camera as it was
        turn = 0,                -- how far it swings round
        -- On the field without the big cards, by side:
        struck = {}, damage = {}, -- how the battle will come out (foresee)
        due = {}, shown = {},    -- a blow has landed on it; its number was shown
        number = {},             -- the number's effect while it is on
        head = {},               -- the top of it on the screen, for the number: x, y
        gone = {[0] = 0, 0},     -- frames it has been fading away, destroyed
        concludes = false,       -- the battle is to be ended on the field
    }
end
local function on_cards() return set("attack") & ON_CARDS ~= 0 end
local function on_field() return set("attack") & ON_FIELD ~= 0 and set("style") == 0 end
local function field_only() return set("attack") & 3 == ON_FIELD end -- then the big cards never come up

-- Its card in an attack: the monster that fights, apart from the one on the field so that neither plays the other's rows.
local function fighter(side, id, tag, view)
    local test, star = set("battle_test"), star_of(read("gDuel_awSavedRecordFlags", "u16", side * 2)) -- as the 3D battle takes it
    if test ~= 0 then -- any two, to measure
        id, star = test + side * set("battle_test_step", 1), 1
    elseif not is_monster(id) then
        return nil
    end
    if tag > 0 then called = true end
    return acquire(id, star, tag, view)
end

-- The last blow has landed. On the field the battle goes on once the attacker is home.
local function struck()
    fight.phase = "over"
    if fight.stage == "cards" then fight.holding = false else fight.due[0], fight.due[1] = true, true end
end

local function start_row(side, m, row)
    if row == REST then
        model.play(m.model, "rest", 100, false)
        fight.row[side] = nil
        yfm.log("attack: side %d back to rest", side)
        return
    end
    if row == "attack" then row = attack_row(m) end
    if not model.play(m.model, row, within(set("attack_speed"), 25, 400), true) then
        fight.row[side] = nil
        if fight.phase == "counter" and side == 1 then struck() end -- it has nothing to answer with
        return
    end
    fight.row[side], fight.last[side] = row, nil
    yfm.log("attack: side %d plays row %d (%d frames)", side, row, model.frames(m.model, row))
end

-- 0 until the row is half way, 1 then, 2 once it is over: at its end, come round, or left.
local function progress(side, m)
    local playing, last = fight.row[side], fight.last[side]
    if not playing then return 0 end
    local row, now, length, stopped = model.at(m.model)
    if row ~= playing then return last and 2 or 0 end
    fight.last[side] = now
    if now >= length or stopped or last and now < last then return 2 end
    return now >= length / 2 and 1 or 0
end

local function blow_lands(side)
    local want, outcome = fight.want, fight.outcome
    if fight.stage == "field" then fight.due[1 - side] = true end
    if outcome == "counter" and side == 0 then
        want[1] = WITHSTAND
    else
        if outcome == "destroyed" then want[1] = HIT
        elseif outcome == "blocked" then want[1] = GUARD
        elseif outcome == "tie" then want[0], want[1] = HIT, HIT
        elseif outcome == "counter" then want[0] = HIT end
        struck()
    end
    yfm.log("attack: side %d's blow lands (%s) after %d frames", side, outcome, fight.frames)
end

local function strike_back()
    fight.phase, fight.landed, fight.want[1] = "counter", false, "attack"
end

-- A fighter's part in this frame, before it is drawn.
local function act(side, m, yaw)
    if not fight then return end
    local row, want = fight.row, fight.want
    fight.rest[side] = fight.rest[side] or {model.body(m.model, yaw)}
    if want[side] then
        start_row(side, m, want[side])
        want[side] = nil
    end
    local how = progress(side, m)
    if fight.phase == (side == 0 and "first" or "counter") and row[side] == attack_row(m) then
        local lands = how >= 1
        if side == 0 and fight.effect then -- its effects say when, or the end of the row if they never do
            local effect = model.effect_state(fight.effect)
            lands = effect and effect.hit or how == 2
        end
        if lands and not fight.landed then
            fight.landed = true
            blow_lands(side)
        end
        if how == 2 then
            if fight.phase == "first" and fight.outcome == "counter" then strike_back() else fight.phase = "over" end
            want[side] = want[side] or REST
        end
    elseif how == 2 and row[side] == HIT then -- destroyed: it stays down until it goes
        model.seek(m.model, HIT, model.frames(m.model, HIT) - 1)
        model.speed(m.model, 0)
        fight.still[side] = true
    elseif how == 2 and side == 1 and fight.phase == "first" and fight.outcome == "counter" then
        strike_back()
    elseif how == 2 then
        want[side] = want[side] or REST
    end
    follow_sounds(side, m, row[side])
end

-- The rows carry a body across the arena's wide floor: only `keep` percent of that shows here, and at most `limit`. What to add.
local function drift(side, m, yaw, scale, keep, limit)
    local rest = fight and fight.rest[side]
    if not rest then return 0, 0, 0 end
    local now, add = {model.body(m.model, yaw)}, {}
    for axis = 1, 3 do
        local full = part(now[axis] - rest[axis], scale)
        add[axis] = within(div(full * keep, 100), -limit, limit) - full
    end
    return add[1], add[2], add[3]
end

-- The duel's camera back where the fight found it, if it is elsewhere now.
local function restore_camera()
    local was = yfm.state.camera
    if not was then return end
    write(VIEW, "s16", DISTANCE, was.distance)
    write(VIEW, "s16", ANGLE, was.angle)
    write(VIEW, "s32", AIM_X, was.x)
    write(VIEW, "s32", AIM_Y, was.y)
    write(VIEW, "s32", AIM_Z, was.z)
    call("ViewState_ApplyOrbit")
    yfm.state.camera = nil
end

local function finish()
    if not fight and not called then return end
    model.effect_end()
    restore_camera()
    release_sounds()
    for i, m in ipairs(yfm.state.monsters) do if m and m.tag > 0 then forget(i) end end
    fight, called, refused = nil, false, {} -- the next fight asks for its own at once
end

---- On the big cards -------------------------------------------------------------------------------------------------------------

local LEAVING = 16             -- frames the monsters fade over at the end, and the cards light up again
local CARD_W, CARD_FEET = 0x8C, 0xAC
local TURNED = QUARTER * 2 // 3 -- towards each other, and their faces still seen
local dimmed = {}

local function recolor(card, level) write(card, "u32", COLOR, read(card, "u32", COLOR) & 0xFF000000 | level * 0x010101) end
local function dim_level() return 0x80 * (100 - percent("battle_dim")) // 100 end

local function undim(side)
    local card = dimmed[side]
    dimmed[side] = nil
    if card and slot(side + 2) == card and read(card, "u32", COLOR) & 0xFFFFFF == dim_level() * 0x010101 then
        recolor(card, 0x80)
    end
end

local function dim(side, card)
    if dimmed[side] ~= card then undim(side) end
    dimmed[side] = card
    recolor(card, dim_level())
end

-- A side's big card while it is up and settled, else nil. On its way to the 3D battle it is up for a few frames only.
local function big_card(side)
    local card, step = slot(side + 2), read(STEP, "u8") & 0xF
    if not in_battle() or step < 3 or step > OUTRO then return nil end
    if step == TO_ARENA or read("gDuel_bAnimatedBattleRequested", "u8") ~= 0 then return nil end
    if slot(side) == 0 and step ~= OUTRO then return nil end
    return card ~= 0 and read(card, "u16", 8) & 0xC4 == 0xC0 and card or nil -- shown, and not fading in
end

local function big_card_monster(side)
    return fighter(side, read("gCardPreview_Resources", "s16", side * 0x40 + 0x30), on_cards() and side + 1 or 0, "screen")
end

-- `size` for a monster as big as this one, between 7 and 16 tenths of it.
local function box(size, natural)
    return within(root(size * size * math.max(natural, 0) // MIDDLING), size * 7 // 10, size * 16 // 10)
end

-- How it stands on its big card, found once for each way it faces: fitted into the card's picture by its height or its width,
-- whichever is met first, and placed by its outline. The screen's view has 4 units to a pixel, from its middle.
local function card_pose(m, yaw)
    local pixels, was = set("battle_pixels"), m.big
    if was and was.yaw == yaw and was.pixels == pixels then return was end
    local wide, high = box(0x96, m.natural), math.min(box(pixels, m.natural), 188)
    local x, _, z, feet = model.body(m.model, yaw)
    local scale, left, top, right, bottom = m.scale, nil, nil, nil, nil
    for _ = 1, 6 do
        left, top, right, bottom = model.bounds(m.model,
            pose("screen", -part(x, scale), -part(feet, scale), -part(z, scale), yaw, scale))
        if not left then break end
        local wanted = math.min(scale * high // (bottom - top), scale * wide // (right - left))
        if wanted > scale * 31 // 32 and wanted < scale * 33 // 32 then break end
        scale = within(wanted, SMALLEST, 0x6000)
    end
    left, top, right, bottom = left or 0, top or 0, right or 0, bottom or 0
    m.big = {yaw = yaw, pixels = pixels, scale = scale, x = part(x, scale), y = part(feet, scale), z = part(z, scale),
        middle = div(left + right, 2) - 160, foot = bottom - 120}
    yfm.log("card %d (natural %d) fits %dx%d on its battle card at %d/4096", m.card, m.natural, right - left, bottom - top, scale)
    return m.big
end

local function begin_on_cards(monsters)
    if fight or not on_cards() or read(STEP, "u8") & 0xF ~= EXCHANGE then return end
    if not monsters[0] or slot(1) ~= 0 and not monsters[1] then return end
    if model.frames(monsters[0].model, "attack") == 0 then return end
    fight = new_fight("cards")
    fight.holding, fight.want[0] = true, "attack"
    local lost = {[0] = read("gDuel_abBattleOutcome", "s8") == -1, read("gDuel_abBattleOutcome", "s8", 1) == -1}
    fight.outcome = slot(1) == 0 and "direct" or OUTCOMES[set("attack_test")] or
        lost[0] and (lost[1] and "tie" or "counter") or lost[1] and "destroyed" or "blocked"
    yfm.log("attack: %s", fight.outcome)
end

local function draw_on_card(side, m, card, fade)
    local yaw = side == 0 and ONE - TURNED or TURNED
    local big = card_pose(m, yaw)
    local x = (read(card, "s16", 0x30) + CARD_W // 2 - big.middle + (side == 0 and -8 or 8) - 160) * 4
    local y = (read(card, "s16", Y) + CARD_FEET - big.foot - 120) * 4
    act(side, m, yaw)
    local dx, dy, dz = drift(side, m, yaw, big.scale, within(set("attack_drift", 35), 0, 100), CARD_W // 2 * 4)
    local where = pose("screen", x - big.x + dx, y - big.y + dy, dz - big.z, yaw, big.scale)
    where.fade, where.table = fade, "face" -- where the big cards are
    where.depth = math.max(0, read(card, "u16", DEPTH) - table_offset(1) - 2) -- over its card, under the numbers
    model.draw(m.model, where)
    m.used = yfm.state.frame
end

-- Whether the big cards are up, and so not the field.
local function draw_on_cards()
    local state, outro = yfm.state, -1 -- frames into the last step, which a load goes on with
    local cards, monsters, fade, shown = {}, {}, 0, set("battle") ~= 0
    if not shown or read(STEP, "u8") & 0xF ~= OUTRO then
        state.outro = -1
    else -- the game fades the cards from the colour they have, by 8 a frame: held up until the monsters are gone
        outro = state.outro + 1
        state.outro = outro
        if outro >= LEAVING then finish() return false end
        local dark = dim_level()
        dimmed = {}
        fade = 255 * (outro + 1) // LEAVING
        for side = 0, 1 do
            local card = big_card(side)
            if card then recolor(card, dark + (0x80 - dark) * (outro + 1) // LEAVING + 8) end
        end
    end
    for side = 0, 1 do
        cards[side] = shown and big_card(side) or nil
        if not cards[side] then undim(side) end
    end
    if not cards[0] and not cards[1] then
        if not fight or fight.stage == "cards" then finish() end
        return false
    end
    if fight and fight.stage == "field" then finish() end -- the cards take over
    state.frame = state.frame + 1
    model.keep_view(false)
    if not begin("screen") then return true end
    for side = 0, 1 do
        local card = cards[side]
        local burning = read(STEP, "u8") & 0xF == DESTROY and read("gDuel_bPresentationCursor", "s8") == side
        monsters[side] = card and not burning and big_card_monster(side) or nil
        if outro < 0 or burning then
            if card and (burning or monsters[side]) then dim(side, card) else undim(side) end
        end
    end
    if on_cards() and not fight and not next(voices) and monsters[0] and (slot(1) == 0 or monsters[1]) then
        load_sounds(monsters) -- some frames before the blow
    end
    begin_on_cards(monsters)
    for side = 0, 1 do if monsters[side] then draw_on_card(side, monsters[side], cards[side], fade) end end
    if fight then fight.frames = fight.frames + 1 end
    return true
end

---- On the field -----------------------------------------------------------------------------------------------------------------

-- The battle lifts the two cards off the field and makes the big ones; it is held there while the two grow on their zones, the
-- attacker crosses, strikes and goes home, and the camera comes in and goes back. Without the big cards ("On the field") the
-- numbers show over the monsters, the destroyed ones fade away, and the battle is ended here.
local APPEAR, CHARGE, CAMERA, VANISH = 12, 20, 24, 16 -- frames
local EFFECT_LIMIT = 900 -- the most frames it waits for the attacker's effects, at the same speed

local function yaw_towards(x, z) return call("ratan2", -x, -z) % ONE end -- at 0 a model faces the player's edge

-- How the battle will come out: which side is struck (-1 destroyed, 1 it stays, 0 untouched) and for how much, before the game
-- has worked it out itself.
local function foresee()
    local defends = slot(1) ~= 0 and read("gDuel_awSavedRecordFlags", "u16", 2) & DEFENDING ~= 0
    local more = call("Duel_CompareBattleStrength", slot(0), slot(1))
    local outcome
    fight.struck, fight.damage = {[0] = 0, 0}, {[0] = 0, 0}
    if more > 0 then
        outcome, fight.struck[1], fight.damage[1] = "destroyed", -1, defends and 0 or more
    elseif more == 0 then
        outcome, fight.struck[1] = "blocked", 1
    elseif more == -1 then
        outcome, fight.struck[0], fight.struck[1] = "tie", -1, -1
    else
        outcome = defends and "blocked" or "counter"
        fight.struck[0], fight.struck[1], fight.damage[0] = defends and 1 or -1, 1, more
    end
    return slot(1) == 0 and "direct" or OUTCOMES[set("attack_test")] or outcome
end

local function field_fighter(side)
    local card = fight.record[side] and record(fight.record[side])
    return card and fighter(side, read(card, "s16", ID), side + FIELD_TAG, "field")
end

local function begin_on_field()
    if fight or not on_field() or slot(0) == 0 or not in_battle() or read(STEP, "u8") ~= PRESENT then return end
    if read("gDuel_bAnimatedBattleRequested", "u8") ~= 0 then return end -- it goes on in the 3D battle
    if read("gDuel_wSelectedTrapCardId", "s16") ~= 0 then return end     -- a trap springs
    fight = new_fight("field")
    local f = fight
    for side = 0, 1 do
        if slot(side) ~= 0 then
            f.record[side] = read(slot(side), "u8", INDEX)
            f.x[side], f.z[side] = ground(f.record[side])
        end
    end
    local attacker, defender = field_fighter(0), field_fighter(1)
    if not attacker or slot(1) ~= 0 and not defender or model.frames(attacker.model, "attack") == 0 then
        f.phase, f.record = "over", {} -- not this battle
        return
    end
    if not f.x[1] then f.x[1], f.z[1] = f.x[0], -f.z[0] end -- nobody there: it goes for the zone across
    local dx, dz = f.x[1] - f.x[0], f.z[1] - f.z[0]
    local length = root(dx * dx + dz * dz)
    -- It strikes from as far as the 3D battle stands the two apart.
    local reach = part(math.abs(attacker.raw_z) + math.abs((defender or attacker).raw_z), attacker.scale)
    f.gap = within(div(reach * set("fight_reach", 100), 100), 0, length)
    f.strike_x = length > 0 and f.x[1] - div(dx * f.gap, length) or f.x[0]
    f.strike_z = length > 0 and f.z[1] - div(dz * f.gap, length) or f.z[0]
    f.yaw = {[0] = yaw_towards(dx, dz), yaw_towards(-dx, -dz)}
    -- The camera swings towards seeing them side on, the nearer way.
    local angle = read(VIEW, "s16", ANGLE)
    local turn = ((call("ratan2", dz, dx) + QUARTER - angle) % ONE + QUARTER) % HALF - QUARTER
    f.turn = div(turn * within(set("fight_turn", 60), 0, 100), 100)
    for side = 0, 1 do -- the cards in the air are hidden
        if slot(side) ~= 0 then write(slot(side), "u16", 8, read(slot(side), "u16", 8) & ~0x40) end
    end
    f.camera = {distance = read(VIEW, "s16", DISTANCE), angle = angle, x = read(VIEW, "s32", AIM_X), y = read(VIEW, "s32", AIM_Y),
        z = read(VIEW, "s32", AIM_Z)}
    f.outcome = foresee()
    if set("effects") ~= 0 then
        local plays
        if defender then plays = model.effect(attacker.model, defender.model)
        else plays = model.effect(attacker.model, f.x[1], f.z[1]) end
        f.effect = plays and attacker.model or nil
    end
    load_sounds({[0] = attacker, defender})
    f.holding = true
    yfm.log("fight: %s, from %d,%d to %d,%d, %d short", f.outcome, f.x[0], f.z[0], f.strike_x, f.strike_z, f.gap)
end

-- The attacker's effects are still to be waited for.
local function effect_busy()
    local effect = fight.effect and model.effect_state(fight.effect)
    return effect and not effect.done and effect.frames < patience(EFFECT_LIMIT) and (effect.started or fight.phase ~= "over")
end

-- The camera of the next frame: the mat of this one is drawn already, and the monsters have to be seen as it was.
local function move_camera()
    local f, was = fight, fight.camera
    local zoom = within(set("fight_zoom", 60), 20, 100)
    local share = smooth(math.min(f.closing > 0 and f.closing or f.frames, CAMERA) * ONE // CAMERA)
    if f.closing > 0 then share = ONE - share end
    write(VIEW, "s16", DISTANCE, was.distance - part(div(was.distance * (100 - zoom), 100), share))
    write(VIEW, "s16", ANGLE, (was.angle + part(f.turn, share)) % ONE)
    write(VIEW, "s32", AIM_X, was.x + part(div(f.at_x + f.x[1], 2) - was.x, share))
    write(VIEW, "s32", AIM_Y, was.y - part(48, share))
    write(VIEW, "s32", AIM_Z, was.z + part(div(f.at_z + f.z[1], 2) - was.z, share))
    call("ViewState_ApplyOrbit")
    yfm.state.camera = was
end

-- Without the big cards, it turns while the camera goes back to the way it will stand.
local function facing(side)
    local yaw = fight.yaw[side]
    if not field_only() or fight.closing == 0 then return yaw end
    local stand = fight.record[side] < 20 and HALF or 0
    local turn = (stand - yaw + HALF) % ONE - HALF
    return (yaw + part(turn, smooth(math.min(fight.closing, CAMERA) * ONE // CAMERA))) % ONE
end

local function draw_fighter(side, m, x, z, share, fade, lifted)
    local yaw, scale, turned = fight.yaw[side], part(m.scale, share), facing(side)
    local c, s = call("rcos", turned), call("rsin", turned)
    local bx, by, bz = part(m.x, share), part(m.y, share), part(m.z, share)
    act(side, m, yaw)
    local keep, limit = within(set("attack_drift", 35), 0, 100), 35 -- half a zone
    if fight.row[side] and fight.row[side] == attack_row(m) then keep, limit = 100, fight.gap end -- all the way to the other
    local dx, dy, dz = drift(side, m, yaw, scale, keep, limit)
    x, z = x - div(c * bx + s * bz, ONE) + dx, z - div(c * bz - s * bx, ONE) + dz -- its body is turned with it
    local where = pose("field", x, dy - by - lifted, z, turned, scale)
    where.fade = fade
    local left, top, right = model.draw(m.model, where)
    if left then fight.head[side] = {div(left + right, 2), top} end
    m.used = yfm.state.frame
end

-- The damage of a blow that has landed, as the big cards show it, over the head of the monster it is for.
local function show_number(side)
    local f, value = fight, fight.damage[side]
    f.shown[side] = true
    local request = f.struck[side] ~= 0 and call("DuelEffect_AllocateRequest", 2) or 0
    if request == 0 then return end
    local owner = side == 1 and not f.record[1] and 0 or side
    local x, y
    if f.head[owner] then
        x, y = f.head[owner][1], f.head[owner][2] - 24
    else
        x, y = model.project("field", owner == 1 and f.x[1] or f.at_x, -lift(), owner == 1 and f.z[1] or f.at_z)
    end
    if owner ~= side then x, y = 160, math.min(y, 120) end -- a direct attack's in the middle of the screen
    local amount = math.abs(value)
    local size, half = math.min(amount // 1000, 2), (#tostring(amount) + 1) * 16 -- a sign and the digits, 32 pixels each
    x, y = within(x, half, 320 - half), math.max(y, 16)
    write(request, "s16", 0, x)
    write(request, "s16", 2, y)
    write(request, "s16", 0x12, within(value, -32767, 32767)) -- and a bigger one, of a mod's "limits", whole in 6
    write(request, "u16", 6, amount > 32767 and math.min(amount, 65535) or 0)
    write(request, "s16", 0x1A, size)
    f.number[side] = request
    call("SD_SEPlayFull", (side == 1 and 0x10 or 0xD) + size)
    yfm.log("fight: side %d's number %d at %d,%d", side, value, x, y)
end

-- The battle goes on before the fight is over: a limit, a setting, the mod turned off. The game's effects (the stars' bonus, the
-- blow) work in the one buffer that a number of ours works in too, and two at once can end the game: so ours are over here,
-- as the game ends one, and none is asked for any more (draw_on_field). While the battle is held, no other effect is on.
local function let_go()
    if not fight or not fight.holding then return end
    for side = 0, 1 do
        local request = fight.number[side]
        if request and read(request, "u8", 0x1C) & 0x80 ~= 0 then write(request, "u8", 0x1C, 0) end
        fight.number[side] = nil
    end
    fight.holding = false
end

-- Every number has been shown and is over, and every destroyed monster is gone.
local function settled()
    local f = fight
    for side = 0, 1 do
        if f.number[side] and read(f.number[side], "u8", 0x1C) & 0x80 ~= 0 then return false end
        f.number[side] = nil
        if f.due[side] and not f.shown[side] or f.still[side] and f.gone[side] < VANISH then return false end
    end
    return true
end
local function falling()
    for side = 0, 1 do
        if fight.row[side] == HIT and (not fight.still[side] or fight.gone[side] < VANISH) then return true end
    end
    return false
end

-- Once the blows are over the attacker goes home, unless it fell, and the camera goes back; then the battle goes on.
local function go_home()
    local f, alone = fight, field_only()
    if f.phase == "over" then
        local fell = f.outcome == "counter" or f.outcome == "tie"
        local home = fell or f.back >= CHARGE
        local waits = alone and falling() or effect_busy()
        if not home and not f.row[0] and not waits then f.back = f.back + 1 end
        if f.closing < CAMERA and (fell or not f.row[0]) and not waits then f.closing = f.closing + 1 end
        if home and f.closing >= CAMERA and (not f.row[0] or f.still[0]) and (not f.row[1] or f.still[1]) and
            (not alone or settled()) and not effect_busy() then
            restore_camera()
            f.holding, f.concludes = false, alone
            yfm.log("fight: over after %d frames", f.frames)
            return
        end
    end
    move_camera()
end

local function draw_on_field()
    local f, alone = fight, field_only()
    if not f or f.stage ~= "field" then return end
    local share, fade, lifted, monsters = ONE, 0, lift(), {}
    if f.frames < APPEAR then share, fade, lifted = growing(f.frames * ONE // APPEAR) end
    if f.frames == APPEAR + CHARGE and f.phase == "first" then f.want[0] = "attack" end -- it is there
    local along = smooth(within(f.frames - APPEAR, 0, CHARGE) * ONE // CHARGE)
    if f.back > 0 then along = ONE - smooth(f.back * ONE // CHARGE) end
    for side = 0, 1 do monsters[side] = field_fighter(side) end
    for side = 0, 1 do
        local m, x, z, its_share, its_fade = monsters[side], f.x[side], f.z[side], share, fade
        if m and side == 0 then
            x, z = x + part(f.strike_x - x, along), z + part(f.strike_z - z, along)
            f.at_x, f.at_z = x, z
        end
        local gone = f.gone[side]
        if m and alone and f.still[side] then -- destroyed: the summon backwards
            if gone >= VANISH then
                m = nil
            else
                if gone == 0 then call("SD_SEPlayFull", 0x1B) end
                local p = gone * ONE // VANISH
                f.gone[side], its_share, its_fade = gone + 1, ONE - part(ONE - SEEDLING, eased(p)), part(255, p)
            end
        end
        if m then draw_fighter(side, m, x, z, its_share, its_fade, lifted) end
    end
    for side = 0, 1 do if alone and f.holding and f.due[side] and not f.shown[side] then show_number(side) end end
    f.frames = f.frames + 1
    if f.holding then go_home() end
end

---- Holding the battle -----------------------------------------------------------------------------------------------------------

-- The battle ends on the field, as its last step would end it: the game works it out (its fade marked as begun, so the field stays
-- up), the cards that are left go back on their zones, their monsters on them, and the two panels slide back in.
local function conclude(original)
    local slide = game.address("DisplayObject_UpdateCosineSlideWithRollReset")
    local panels = {[0xC] = read("gDuel_pTerrainIcon", "pointer"), [0x118] = read("gDuel_pLifePointsPanel", "pointer")}
    if panels[0xC] == 0 or panels[0x118] == 0 then return original() end
    fight.concludes = false
    write(STEP, "u8", 0, RESOLVE | 0x80)
    original()
    for side = 0, 1 do
        local card = slot(side)
        if card ~= 0 and read("gDuel_abBattleOutcome", "s8", side) >= 0 then
            local index = read(card, "u8", INDEX)
            local at, zone = record(index), index % 15 - 4
            local number = read(card, "u8", INDEX + 1)
            -- a player's card on the opponent's side (a mod's doing): DUEL_HELD_DECK_NUMBER (duel_scene.h)
            call("Duel_SetupFieldCardFromDeck", index, index >= 15 and number < 40 and number | 0x100 or number)
            local kept = read("gDuel_awSavedRecordFlags", "u16", side * 2) & (DEFENDING | STAR_2) | (side == 0 and USED or 0)
            write(at, "u16", FLAGS, read(at, "u16", FLAGS) | kept)
            write(at, "s16", MODIFIER, read("gDuel_awSavedStatModifiers", "s16", side * 2))
            write(at, "s16", DEFENSE_MODIFIER, read("gDuel_awSavedDefenseModifier", "s16", side * 2))
            local object = read(at, "pointer")
            call("Duel_ApplyCardObjectFlags", object)
            if zone >= 1 and zone <= 5 then
                local summon = yfm.state.summons[index // 15 * 5 + zone]
                summon.card, summon.landed, summon.elapsed = read(at, "s16", ID), true, 0xFFFF
                summon.y = object ~= 0 and read(object, "s16", Y) or 0
            end
        end
    end
    for side = 0, 1 do call("DisplayObject_ReleaseIfPresent", slot(side)) end
    for x, panel in pairs(panels) do
        write(panel, "s16", 0x28, x) -- where it slides to
        write(panel, "u16", 0x2A, read(panel, "u16", Y))
        write(panel, "u16", 0x2C, 16) -- frames
        write(panel, "u8", 0x6C, 1)
        write(panel, "function", 0x24, slide)
    end
    write(SCENE, "u16", 0, 5) -- after a battle
    yfm.log("fight: the battle ends on the field")
end

local function holds(f)
    if not f.holding or f.held >= patience(LIMIT) or set("style") ~= 0 then return false end
    if f.stage == "field" then return read(STEP, "u8") == PRESENT and on_field() end
    return read(STEP, "u8") & 0xF == EXCHANGE and on_cards() and set("battle") ~= 0
end

local function update_battle(original)
    local f = fight
    if f and holds(f) then
        f.held = f.held + 1
        return
    end
    if f and f.stage == "field" then
        if f.holding then -- let go early: the limit, or a setting
            restore_camera()
            let_go()
        end
        if f.concludes and field_only() and read(STEP, "u8") == PRESENT and in_battle() then
            if read("gFade_State", "u8", 6) & 0x80 == 0 then return conclude(original) end -- no fade of the screen is on
            f.held = f.held + 1
            if f.held < patience(LIMIT) then return end
            f.concludes = false
        end
    end
    original()
end

---- Card art ---------------------------------------------------------------------------------------------------------------------

-- An upright picture on each monster's card, all of one height, found by looking where its top and foot come out on the screen.
local cutouts, refreshed = {}, nil

local function cutout(card)
    local one, count, oldest = cutouts[card], 0, nil
    if not one then
        for id, other in pairs(cutouts) do
            count = count + 1
            if not oldest or other.used < cutouts[oldest].used then oldest = id end
        end
        if count >= PLACES then
            model.free(cutouts[oldest].picture)
            cutouts[oldest] = nil
        end
        local picture, w, h = model.card_picture(card)
        if not picture then return nil end
        one = {picture = picture, w = w, h = h}
        cutouts[card] = one
    end
    one.used = yfm.state.art_frame
    return one
end

-- The light around it: a soft square, brightest at the cutout's edge (INNER of it is behind the cutout), rounded at the corners.
-- Its picture is worked out here, where there is time for it, and made with the first cutout. `false`: there was no room for it.
local GLOW, INNER = 48, 0.30
local glow, glow_texels, glow_colors
do
    local texels, colors, middle = {}, {"\0\0"}, (GLOW - 1) / 2
    local function outside(i) return math.max(math.abs((i - middle) / middle) - INNER, 0) end
    for y = 0, GLOW - 1 do
        local dy = outside(y)
        for x = 0, GLOW - 1 do
            local dx = outside(x)
            local far = math.min(math.sqrt(dx * dx + dy * dy) / (1 - INNER), 1)
            texels[#texels + 1] = string.char(math.floor((1 - far) * (1 - far) * 255 + 0.5))
        end
    end
    for i = 1, 255 do
        local light = i * 31 // 255
        colors[i + 1] = ("<I2"):pack(0x8000 | light << 10 | light << 5 | light)
    end
    glow_texels, glow_colors = table.concat(texels), table.concat(colors)
end

local function draw_glow(depth, x, y, w, h)
    local reach, period = set("glow_reach"), set("glow_period")
    if set("glow") == 0 or reach < 1 or period < 1 then return end
    if glow == nil then glow = model.picture(GLOW, GLOW, glow_texels, glow_colors) or false end
    local half_w, half_h = math.floor(w / (2 * INNER) * reach / 100), math.floor(h / (2 * INNER) * reach / 100)
    if not glow or half_w < 1 or half_h < 1 then return end
    local wave = math.sin(2 * math.pi * (yfm.state.art_frame % period) / period) * 0.5 + 0.5
    local level = 0.35 + (1 - 0.35) * wave -- never quite off
    local function light(key) return math.floor(set(key) * level) & 0xFF end
    model.quad(glow, {left = x - half_w, top = y - half_h, right = x + half_w, bottom = y + half_h, depth = depth,
        blend = "add", tint = light("glow_r") << 16 | light("glow_g") << 8 | light("glow_b")})
end

local function cutout_height()
    local target, height = set("pixels"), 700
    for _ = 1, 5 do
        local _, foot = model.project("field", 0, -lift(), 0)
        local _, top = model.project("field", 0, -lift() - height, 0)
        if foot <= top then break end
        local wanted = height * target // (foot - top)
        if wanted > height * 15 // 16 and wanted < height * 17 // 16 then break end
        height = within(wanted, 16, 8192)
    end
    return height
end

local function draw_art()
    if not seen_across() then return end
    local refreshes = call("Cards_Refreshes")
    if refreshed ~= refreshes then -- the editor may have given a card another picture
        refreshed = refreshes
        for _, one in pairs(cutouts) do model.free(one.picture) end
        cutouts = {}
    end
    yfm.state.art_frame = yfm.state.art_frame + 1
    model.keep_view(true)
    if not begin("field") then return end
    local height = cutout_height()
    for zone = 1, 10 do
        local index = zone_record((zone - 1) // 5, (zone - 1) % 5 + 1)
        local card = record(index)
        local id = read(card, "s16", ID)
        local one = read(card, "u16", FLAGS) & (OCCUPIED | FACE_DOWN) == OCCUPIED and is_monster(id) and cutout(id)
        if one then
            local x, z = ground(index)
            local foot_x, foot, depth = model.project("field", x, -lift(), z)
            local top_x, top = model.project("field", x, -lift() - height, z)
            local h = foot - top
            if h > 0 then
                local w, middle = h * one.w // one.h, div(foot_x + top_x, 2)
                depth = math.max(depth - set("depth"), 0)
                model.quad(one.picture, {left = middle - w // 2, top = top, right = middle + w // 2, bottom = foot, depth = depth})
                draw_glow(depth, middle, div(top + foot, 2), w, h)
            end
        end
    end
end

---- What the game calls ----------------------------------------------------------------------------------------------------------

-- stop() puts back what the script has changed of the game's own, but is not called after an error, and the script is over then: so
-- what the game calls goes through this. (After an error of the budget nothing can run any more.)
local function guarded(run)
    return function(...)
        local well, why = pcall(run, ...)
        if not well then
            pcall(stop)
            error(why, 0)
        end
    end
end

local hooked = {}
local function hook(name, with)
    if hooked[name] then return end
    hooked[name] = true
    local well, why = pcall(game.hook, name, guarded(with))
    if not well then yfm.log("goes on without %s: %s", name, why) end -- the monsters are there all the same
end

frame = guarded(function()
    if fight and fight.stage == "field" and not in_battle() then finish() end -- the battle is over
    if set("style") ~= 0 then return draw_art() end
    unpack_sounds()
    if set("attack") ~= 0 then hook("DuelScene_UpdateBattle", update_battle) end
    if summoning() then hook("Duel_RenderFieldCard3D", draw_card) end
    if draw_on_cards() or not model.field() then return end
    local across, share, height, all = seen_across(), ONE, ONE, {}
    if not across then
        if set("board") == 0 then return end
        share, height = overhead_size()
    end
    yfm.state.frame = yfm.state.frame + 1
    model.keep_view(across) -- the field seen across has always been left with the monsters' geometry
    if not begin("field") then return end
    for side = 0, 1 do
        for zone = 1, 5 do all[#all + 1] = standing(side, zone, not across) end
    end
    for _, one in ipairs(all) do draw_standing(one, share, height) end
    if across then
        begin_on_field()
        draw_on_field()
    end
end)

-- A save state was loaded: the monsters of the field go on where they were, as if nothing had been loaded. A fight in it begins
-- again, from the camera it began with. What did not come back is loaded once it is to be drawn.
function reset()
    fight, called, dimmed, refused = nil, false, {}, {}
    restore_camera()
    release_sounds()
    for i, m in ipairs(yfm.state.monsters) do
        if m and not model.has(m.model) then
            yfm.state.monsters[i] = false
        elseif m and m.tag > 0 then
            forget(i)
        end
    end
    for card, one in pairs(cutouts) do if not model.has(one.picture) then cutouts[card] = nil end end
    if not glow or not model.has(glow) then glow = nil end
end

function stop()
    for side = 0, 1 do undim(side) end
    let_go()
    restore_camera()
end
