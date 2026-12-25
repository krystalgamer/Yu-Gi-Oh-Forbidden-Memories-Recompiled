-- The Hand camera mod (mods/hand-camera, in C) as a script: while the hand is up, L1 and R1 turn the duel's camera around the
-- mat and L3 and R3 zoom it. It reaches into the game by the decompilation's names ("script_game" in mod.json).
local game = yfm.game
local HAND, TURN, NEAR, FAR = 4, 0x1000, 200, 1400
local DISTANCE, ANGLE = 0, 2 -- in gViewState_Current (src/game/view_state_orbit.h)

local function hand_up()
    return game.read("gMain_apFrameServiceCallbacks", "function", 3 * 4) == game.address("Duel_DrawFieldCards")
        and game.read("gDuel_wSceneStateFlags", "u16") & 0xF == HAND
end

local function held(key, default)
    return yfm.input.pad(0) & yfm.setting(key, default) ~= 0 and 1 or 0
end

function frame()
    local turn = held("turn_right", 0x0800) - held("turn_left", 0x0400)
    local zoom = held("zoom_out", 0x0004) - held("zoom_in", 0x0002)
    if turn == 0 and zoom == 0 or not hand_up() then return end
    local angle = game.read("gViewState_Current", "s16", ANGLE) + turn * yfm.setting("turn_speed", 20)
    local distance = game.read("gViewState_Current", "s16", DISTANCE) + zoom * yfm.setting("zoom_speed", 6)
    game.write("gViewState_Current", "s16", ANGLE, angle % TURN)
    game.write("gViewState_Current", "s16", DISTANCE, math.max(NEAR, math.min(FAR, distance)))
    game.call("ViewState_ApplyOrbit")
end
