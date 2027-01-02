-- The AI Hard Mode mod (README.md beside this file): the planner first, which knows nothing of the game but the board, the options
-- and the rules it is given; then what reads the game and writes the decision there. No opponent's table, script or card in play is
-- changed: the plan is the game's own pending selection, and the game carries it out.
--
-- It was C up to version 1.0 and keeps its ways: arrays are 0-based, flags are bits, and a function used as a condition gives 0 or
-- 1. tests/pc/ai_hard_mode_test.c says what the planner is to decide, tests/pc/ai_hard_decisions.txt what it did for 250 boards.
local P = {}
local WIN, UNSEEN, HAND = 1000000, 1800, 20
local USED, DOWN, DEFENSE, IMMUNE, PIERCE, DOOM, DOOM_SPARE = 0x4000, 0x1000, 0x0800, 0x0010, 0x0020, 0x0040, 0x0080
local WHEN_SUMMON, WHEN_FLIP, WHEN_DRAW, WHEN_COMBAT, WHEN_DESTROYED, WHEN_DESTROY_OPPONENT, WHEN_FACE_UP = 0, 1, 2, 3, 4, 5, 6
local DO_MAGIC, DO_BOOST, DO_HEAL, DO_DAMAGE, DO_DESTROY, DO_CHANGE_FIELD = 0, 1, 2, 3, 4, 5
local TARGET_SELF, TARGET_OWN, TARGET_OTHERS, TARGET_OPPONENT, TARGET_ALL, TARGET_BATTLE = 0, 1, 2, 3, 4, 5
local EACH_NONE, EACH_OWN, EACH_OPPONENT, EACH_ALL = 0, 1, 2, 3
local RESET_COPY, RESET_SUMMON, RESET_DUEL, RESET_TURN = 0, 0, 1, 2
local FX_DEPTH, FX_MAX = 2, 8

local function max(a, b) return a > b and a or b end
local function min(a, b) return a < b and a or b end
local function clamp(n) return n < 0 and 0 or n > 9999 and 9999 or n end
-- C's division, toward zero
local function div(a, b)
    local q = a // b
    if q < 0 and q * b ~= a then q = q + 1 end
    return q
end
local function mod(a, b) return a - div(a, b) * b end
local function bool(b) return b and 1 or 0 end
local function short(n) return (n + 0x8000) % 0x10000 - 0x8000 end
-- a C struct assigned is a copy of it, to its last table
local function copy(t)
    local c = {}
    for k, v in pairs(t) do c[k] = type(v) == "table" and copy(v) or v end
    return c
end
local function new_card()
    return {id = 0, effect = 0, type = 0, attack = 0, defense = 0, star = 0, star2 = 0, flags = 0, worth = 0, zone = 0}
end
local function copy_card(c)
    return {id = c.id, effect = c.effect, type = c.type, attack = c.attack, defense = c.defense, star = c.star, star2 = c.star2,
            flags = c.flags, worth = c.worth, zone = c.zone}
end
-- a board to change monsters on: its rows are its own, the rest is the other board's
local function copy_board(b)
    local c = {}
    for k, v in pairs(b) do c[k] = v end
    local own, enemy = b.own, b.enemy
    c.own = {[0] = copy_card(own[0]), copy_card(own[1]), copy_card(own[2]), copy_card(own[3]), copy_card(own[4])}
    c.enemy = {[0] = copy_card(enemy[0]), copy_card(enemy[1]), copy_card(enemy[2]), copy_card(enemy[3]), copy_card(enemy[4])}
    return c
end
local function new_decision()
    local s = {}
    for i = 0, 11 do s[i] = 0 end
    return {selection = s, result = 0, score = 0, nodes = 0}
end
local function monster(c) return c.id ~= 0 and c.type < 20 and 1 or 0 end
local function value(c) return max(c.attack, c.defense) + c.worth end
local function occupied(row)
    local n = 0
    for i = 0, 4 do if row[i].id ~= 0 then n = n + 1 end end
    return n
end

function P.retail_star_bonus(a, b)
    local start = a >= 7 and 7 or 1
    local size = a >= 7 and 4 or 6
    if a < 1 or a > 10 or b < start or b >= start + size then return 0 end
    if mod(a - start + 1, size) == b - start then return 500 end
    if mod(a - start + size - 1, size) == b - start then return -500 end
    return 0
end

function P.StarBonus(a, b)
    -- In the game, the game's own matchup, which follows a mod's
    -- "guardian_stars" (stars 11-15 included); no star is no bonus.
    if P.StarMatchup ~= nil then
        return bool(a >= 1 and a <= 15 and b >= 1 and b <= 15) ~= 0 and P.StarMatchup(a, b) or 0
    end
    return P.retail_star_bonus(a, b)
end

function P.KeepValue(c)
    if c.id == 0 then return 0 end
    if monster(c) ~= 0 then return value(c) end
    if c.effect == 337 or c.effect == 348 or c.effect == 672 then return 3000 end
    if c.type == 23 or c.type == 21 then return 1400 end
    return 800
end

-- Damage is worth 4 a point, and a lethal amount is worth the duel: the
-- opponent's LP for the AI's damage, the AI's own for the player's.
function P.fx_damage(lp, amount, each)
    local value = each ~= 0 and div(amount * 4, 2) or amount * 4
    return value + (amount >= lp and WIN or 0)
end

-- A heal is worth what the spell planner makes one worth (amount * 3 while
-- the AI has less than 2500 LP, else amount * 1), and -- when the heal makes
-- the AI survive the next turn's damage that would otherwise end it -- what
-- a play that saves the duel is worth (WIN, or half when nothing else
-- does). The loss is guarded()'s: each monster's loss in its safer stance,
-- or the direct attacks once all of them fall.
function P.fx_heal(b, side, amount, each)
    -- The healed side's own life points: the AI's (side 0) or the player's.
    local lp = side ~= 0 and b.enemy_lp or b.lp
    -- Only the AI's own maximum is known: the player's heal is not capped.
    local loss = side ~= 0 and 0 or P.guarded(b)
    local useful = side ~= 0 and amount or min(amount, max(0, b.max_lp - lp))
    local value
    if each ~= 0 then useful = div(useful, 2) end
    value = useful * (lp < 2500 and 3 or 1)
    -- guarded() already counts a lethal next turn as half a win, so compare
    -- with that term taken back out: the raw loss it found. The heal saves
    -- the duel when that loss would have ended it and no longer does.
    if loss >= div(WIN, 2) then loss = loss - div(WIN, 2) end
    if lp <= loss and lp + useful > loss then value = value + div(WIN, 2) end
    return value
end

-- How deep fx_worth may nest: it asks the attack search, which asks it
-- again (see fx_worth).
P.s_fx_depth = 0

-- A boost's worth: what the attack search gains from the row it boosts --
-- its owner's (side 0: the AI's own, 1: the player's).
function P.fx_boost(b, o, e, side, slot)
    local i, before, after, score
    if e.attack == 0 and e.defense == 0 then return 0 end
    local next = copy_board(b)
    local cheap = copy(o)
    cheap.budget = min(128, o.budget)
    -- The monsters the target reaches, as monster_effects_duel.c's reaches()
    -- reads it, from the effect's owner (`side`): self is the source, own its
    -- row, others its row without itself, opponent the other row, all both.
    -- "battle" is the monster it battles: not known before the attack.
    for i = 0, 4 do
        local owner = ((e.target == TARGET_SELF or e.target == TARGET_OWN or
                        e.target == TARGET_OTHERS or e.target == TARGET_ALL) and
                       not (e.target == TARGET_SELF and i ~= slot) and
                       not (e.target == TARGET_OTHERS and i == slot)) and 1 or 0
        local other = (e.target == TARGET_OPPONENT or e.target == TARGET_ALL) and 1 or 0
        local own = side ~= 0 and next.enemy[i] or next.own[i]
        local foe = side ~= 0 and next.own[i] or next.enemy[i]
        if owner ~= 0 and own.id ~= 0 then
            own.attack = clamp(own.attack + e.attack)
            own.defense = clamp(own.defense + e.defense)
        end
        if other ~= 0 and foe.id ~= 0 then
            foe.attack = clamp(foe.attack + e.attack)
            foe.defense = clamp(foe.defense + e.defense)
        end
    end
    before = P.attacks(b, cheap).score
    after = P.attacks(next, cheap).score
    -- The attack search's gain, from the AI's side of the score: the AI's own
    -- row boosted is a gain, the player's a loss (the AI's attacks get worse),
    -- both (all) whatever the search nets. A "for_each" count is unknown: half.
    score = e.each ~= 0 and div(after - before, 2) or after - before
    return side ~= 0 and -score or score
end

-- The monsters a "for_each" of the enemy at `slot` counts, as the game
-- does (monster_effects_duel.c's counted()): the owner side's face-up
-- monsters, the other side's or both. -1 when it cannot be known: the type
-- and attribute filters are not on this board.
function P.fx_each_count(b, e, side)
    local own, enemy, i = 0, 0, 0
    if e.each == EACH_NONE then return 1 end
    -- A face-down monster is not counted yet; the hidden enemy's id (-1) is
    -- one, as counted() takes a card that is there.
    for i = 0, 4 do
        if b.own[i].id > 0 and (b.own[i].flags & DOWN) == 0 then own = own + 1 end
        if b.enemy[i].id ~= 0 and (b.enemy[i].flags & DOWN) == 0 then enemy = enemy + 1 end
    end
    -- whose is relative to the effect's owner, as counted() reads it.
    if e.each == EACH_OWN then return side ~= 0 and enemy or own end
    if e.each == EACH_OPPONENT then return side ~= 0 and own or enemy end
    if e.each == EACH_ALL then return own + enemy end
    return -1
end

-- The damage the enemy at `slot` does the AI with its "combat" effects.
function P.fx_combat_damage(b, slot)
    local i, damage = 0, 0
    while i < b.enemy_fx_count[slot] do
        local e = b.enemy_fx[slot][i]
        local count
        if e.when ~= WHEN_COMBAT or e.action ~= DO_DAMAGE then goto continue end
        count = P.fx_each_count(b, e, 1)
        -- An unknown count is at least one and at most the field: half the
        -- field's, as the half-unknown rule puts it.
        if count < 0 then count = div(5 + 5, 2) end
        damage = damage + e.amount * count
        ::continue::
        i = i + 1
    end
    return damage
end

-- The damage the AI's monster at `slot` does the opponent with its
-- "destroyed" effects: compared with life points, never with a worth.
function P.fx_destroyed_damage(b, slot)
    local i, damage = 0, 0
    while i < b.own_fx_count[slot] do
        if b.own_fx[slot][i].when == WHEN_DESTROYED and b.own_fx[slot][i].action == DO_DAMAGE then
            damage = damage + b.own_fx[slot][i].amount
        end
        i = i + 1
    end
    return damage
end

-- What one entry of `side` (0 own, 1 enemy) at `slot` does, from `when` on.
-- A "magic" entry is a retail card's effect: its value is the spell planner's
-- when the rules can say what the card is, and nothing otherwise.
function P.fx_worth(b, o, r, side, slot, when)
    local list = side ~= 0 and b.enemy_fx[slot] or b.own_fx[slot]
    local n = side ~= 0 and b.enemy_fx_count[slot] or b.own_fx_count[slot]
    local i, score = 0, 0
    -- fx_worth asks the attack search (a "magic" through spell(), a boost
    -- through attacks()), which asks fx_worth again for a kill's draw worth:
    -- past FX_DEPTH an inner entry is worth nothing, so it ends.
    local entered = P.s_fx_depth < FX_DEPTH
    if not entered then return 0 end
    P.s_fx_depth = P.s_fx_depth + 1
    while i < n do
        local e = list[i]
        local worth = 0
        if e.when ~= when then goto continue end
        if e.action == DO_DAMAGE then
            worth = P.fx_damage(side ~= 0 and b.lp or b.enemy_lp, e.amount, e.each)
        elseif e.action == DO_HEAL then
            worth = P.fx_heal(b, side, e.amount, e.each)
        elseif e.action == DO_BOOST then
            worth = P.fx_boost(b, o, e, side, slot)
        elseif e.action == DO_DESTROY then
            local j
            -- "battle" takes only the monster it battles, which is not known
            -- before the attack: nothing here (the battle's own score has it).
            if e.target ~= TARGET_BATTLE then
                for j = 0, 4 do
                    local c = side ~= 0 and b.own[j] or b.enemy[j]
                    if c.id == 0 or (e.target == TARGET_SELF and j ~= slot) then goto cont end
                    worth = worth + (c.id < 0 and 1400 or value(c) + 400)
                    ::cont::
                end
                if e.each ~= 0 then worth = div(worth, 2) end
            end
        elseif e.action == DO_MAGIC then
            if r ~= nil and r.card ~= nil and e.card > 0 then
                local magic = r.card(e.card)
                local target, first = 0, 0
                magic.type = 20
                if magic.effect == 0 then magic.effect = e.card end -- a mod replaced it, but what the monster does is the disc's
                worth = P.spell(b, o, r, magic)
            end
        else
            worth = 0
        end
        -- Its conditions are not weighed (the board has no MonsterEffectEx):
        -- it may not fire at all, so it is worth half, never certain.
        if e.conds ~= 0 then worth = div(worth, 2) end
        score = score + worth
        ::continue::
        i = i + 1
    end
    P.s_fx_depth = P.s_fx_depth - 1
    return score
end

function P.enemy_perm_immune(b, own_slot, enemy_slot)
    if (b.enemy[enemy_slot].flags & IMMUNE) ~= 0 then return 1 end
    if own_slot >= 0 and (b.enemy_immune[enemy_slot] & (1 << own_slot)) ~= 0 then return 1 end
    return 0
end

function P.enemy_immune(b, own_slot, enemy_slot, hits)
    if P.enemy_perm_immune(b, own_slot, enemy_slot) ~= 0 then return 1 end
    return bool(hits < b.enemy_shields[enemy_slot])
end

function P.own_pierces(b, own_slot, enemy_slot)
    if (b.own[own_slot].flags & PIERCE) ~= 0 then return 1 end
    return bool((b.own_pierce[own_slot] & (1 << enemy_slot)) ~= 0)
end

function P.own_perm_immune(b, c, own_slot, enemy_slot)
    if (c.flags & IMMUNE) ~= 0 then return 1 end
    if own_slot >= 0 and enemy_slot >= 0 and (b.own_immune[own_slot] & (1 << enemy_slot)) ~= 0 then return 1 end
    return 0
end

function P.enemy_pierces(b, enemy_slot, c, own_slot)
    if (b.enemy[enemy_slot].flags & PIERCE) ~= 0 then return 1 end
    if own_slot >= 0 and (b.enemy_pierce[enemy_slot] & (1 << own_slot)) ~= 0 then return 1 end
    return 0
end

-- Hidden cards arrive redacted (id=-1), with no secret identity or stats,
-- and are taken as 1800 ATK; so is a monster the opponent may still play
-- (`unknown`). Enemies in `dead` are gone by then.

-- Enemy `e`'s battle edge on own `c` (HmBoard.hit): only a field monster has one.
function P.threat_edge(b, e, c, defense)
    return c.zone >= 1 and c.zone <= 5 and b.hit[e][c.zone - 1][bool(defense ~= 0)] or 0
end

function P.threat_slot(b, c, own_slot, defense, dead, unknown)
    local loss, i, diff, breakers = 0, 0, 0, 0
    local shields = own_slot >= 0 and b.own_shields[own_slot] or 0
    if b.enemy_pinned ~= 0 then return 0 end
    if shields > 0 and (c.flags & IMMUNE) == 0 then
        for i = 0, 4 do if b.enemy[i].id ~= 0 and (dead & (1 << i)) == 0 then
            local e = b.enemy[i]
            local power = e.id < 0 and UNSEEN or e.attack + P.StarBonus(e.star, c.star) + P.threat_edge(b, i, c, defense)
            if power > (defense ~= 0 and c.defense or c.attack) and P.own_perm_immune(b, c, own_slot, i) == 0 then
                breakers = breakers + 1
            end
        end end
        if unknown ~= 0 and UNSEEN > (defense ~= 0 and c.defense or c.attack) then
            breakers = breakers + 1
        end
    end
    for i = 0, 4 do if b.enemy[i].id ~= 0 and (dead & (1 << i)) == 0 then
        local e = b.enemy[i]
        local power = e.id < 0 and UNSEEN or e.attack + P.StarBonus(e.star, c.star) + P.threat_edge(b, i, c, defense)
        diff = power - (defense ~= 0 and c.defense or c.attack)
        if diff > 0 then
            local pierce = bool(e.id > 0 and P.enemy_pierces(b, i, c, own_slot) ~= 0)
            local dmg = bool(defense ~= 0 and pierce == 0) ~= 0 and 0 or diff
            local immune = P.own_perm_immune(b, c, own_slot, i) ~= 0 or (shields > 0 and breakers <= shields)
            loss = max(loss, dmg + (immune and 0 or div(value(c), 2)))
        end
    end end
    diff = UNSEEN - (defense ~= 0 and c.defense or c.attack)
    if unknown ~= 0 and diff > 0 then
        local immune = (c.flags & IMMUNE) ~= 0 or (shields > 0 and breakers <= shields)
        loss = max(loss, (defense ~= 0 and 0 or diff) + (immune and 0 or div(value(c), 2)))
    end
    return loss
end

function P.safety_slot(b, slot, defense) return P.threat_slot(b, b.own[slot], slot, defense, 0, 0) end
function P.safety(b, c, defense) return P.threat_slot(b, c, -1, defense, 0, 0) end

-- Own `c`'s battle edge attacking enemy `e` in its position (HmBoard.edge).
function P.attack_edge(b, c, e)
    return c.zone >= 1 and c.zone <= 5 and b.edge[c.zone - 1][e][bool((b.enemy[e].flags & DEFENSE) ~= 0)] or 0
end

-- The retail field script's twenty walls, sent to defense before any attack.
function P.wall(id)
    local ids = {72, 362, 366, 2, 40, 83, 88, 121, 156, 170,
                 255, 274, 277, 369, 416, 418, 449, 468, 497, 518, 0}
    local i = 0
    while ids[i + 1] ~= 0 do
        if ids[i + 1] == id then return 1 end
        i = i + 1
    end
    return 0
end

-- A wall by its stats: at least twice as much DEF as ATK (or one of those
-- twenty). Left in attack after a fight it wins only by a star or an edge,
-- or after a direct attack, it is the opponent's free hit, so with
-- situational defense it attacks only in a sequence that wins the duel, or
-- while Swords holds the opponent through its next turn.
function P.holds(c)
    return bool(c.defense > c.attack and (P.wall(c.effect) ~= 0 or c.defense >= 2 * c.attack))
end

function P.wall_held(b, o, c)
    return bool(o.defense ~= 0 and b.enemy_pinned == 0 and P.holds(c) ~= 0)
end

-- Each star is scored by the plan it leads to, in the field planner's
-- terms: hold (the safer stance's loss), or win a fight (what it removes
-- and deals) and stay in attack through the opponent's turn. A star that
-- only helps an attack the monster will not make does not decide: a wall
-- fights only to win the duel.
function P.ChooseStar(b, o, c, pinned)
    local choice, best, answer, i = 0, -0x3fffffff, 0, 0
    local wall_only = P.wall_held(b, o, c) ~= 0
    for choice = 0, 1 do
        local current = copy_card(c)
        local up, down, score
        -- A card with one star (no second, or the same twice) has no choice.
        if choice ~= 0 and (c.star2 == 0 or c.star2 == c.star) then break end
        current.star = choice ~= 0 and c.star2 or c.star
        up = P.safety(b, current, 0); down = P.safety(b, current, 1)
        score = -min(up, down)
        if pinned == 0 then for i = 0, 4 do if b.enemy[i].id > 0 then
            local e = b.enemy[i]
            local defends = bool((e.flags & DEFENSE) ~= 0) ~= 0
            local diff = c.attack + P.StarBonus(current.star, e.star) -
                (defends and e.defense or e.attack) + P.attack_edge(b, c, i)
            if diff > 0 then
                local immune = (e.flags & IMMUNE) ~= 0 or b.enemy_shields[i] > 0
                local damage = (not defends or (c.flags & PIERCE) ~= 0) and diff or 0
                local removed = immune and 0 or value(e) + 400
                if (damage > 0 or removed > 0) and (not wall_only or damage >= b.enemy_lp) then
                    score = max(score, damage * 4 + removed - up)
                end
            end
        end end end
        if score > best then best = score; answer = choice end
    end
    return answer
end

-- The rules a field plan was given, for the helpers that need a card's
-- effects (fx_worth's "magic"): set by Hm_PlanField, 0 outside a plan.
P.plan_rules = nil

-- An attacker stays in attack position through the opponent's turn: what
-- that costs over the safer stance it could otherwise take.
function P.exposed(b, slot, dead)
    local a = b.own[slot]
    return max(0, P.threat_slot(b, a, slot, 0, dead, 1) - P.threat_slot(b, a, slot, 1, dead, 1))
end

-- A trade that takes the last monster, one that would otherwise hold
-- (in defense against no more ATK than its DEF, or in attack against less
-- than its ATK), leaves the field open to a direct attack from what the
-- opponent still has, or may play.
function P.emptied(b, attacker, dead, target)
    local i, most, top, breaks, beats = 0, UNSEEN, 0, 0, 0
    local a = b.own[attacker]
    if b.enemy_pinned ~= 0 then return 0 end
    for i = 0, 4 do if i ~= attacker and monster(b.own[i]) ~= 0 then return 0 end end
    for i = 0, 4 do if b.enemy[i].id ~= 0 and (dead & (1 << i)) == 0 then
        top = b.enemy[i].id < 0 and UNSEEN or b.enemy[i].attack + P.StarBonus(b.enemy[i].star, a.star)
        if top + P.threat_edge(b, i, a, 1) > a.defense then breaks = 1 end
        if top + P.threat_edge(b, i, a, 0) >= a.attack then beats = 1 end
    end end
    if breaks ~= 0 and beats ~= 0 then return 0 end
    dead = dead | target
    for i = 0, 4 do if b.enemy[i].id > 0 and (dead & (1 << i)) == 0 then most = max(most, b.enemy[i].attack) end end
    return most
end

function P.attack_options(s, used, dead, hits)
    local i, j, n, targets = 0, 0, 0, 0
    local out = {}
    for j = 0, 4 do if s.b.enemy[j].id ~= 0 and (dead & (1 << j)) == 0 then targets = targets + 1 end end
    for i = 0, 4 do
        local a = s.b.own[i]
        local walled
        if monster(a) == 0 or (a.flags & USED) ~= 0 or (used & (1 << i)) ~= 0 then goto continue end
        walled = P.wall_held(s.b, s.o, a)
        if targets == 0 then
            -- A 0 ATK attack changes nothing and would tie any sequence.
            if a.attack > 0 then
                out[n] = {a = i, t = -1, damage = a.attack, removed = 0, lost = 0,
                          gain = a.attack * 4 - P.exposed(s.b, i, dead), uncertain = 0, walled = walled}
                n = n + 1
            end
            goto continue
        end
        for j = 0, 4 do
            local e = s.b.enemy[j]
            local move = {a = 0, t = 0, damage = 0, removed = 0, lost = 0, gain = 0, uncertain = 0, walled = 0}
            local diff
            move.a = i
            move.t = j
            move.walled = walled
            if e.id == 0 or (dead & (1 << j)) ~= 0 then goto continue_j end
            if e.id < 0 then
                -- A declared risk policy on what anyone can see, the card's
                -- position, never a peek at the hidden card. Either way the
                -- attacker is left in attack position (exposed).
                if s.o.blind_risk == 0 then goto continue_j end
                move.uncertain = 1
                if (e.flags & DEFENSE) ~= 0 and s.o.blind_defense ~= 0 then
                    -- A failed attack on a defender costs the difference in
                    -- LP, not the attacker. The card is taken as the unseen
                    -- 1800 DEF, beaten as often as the ATK covers twice
                    -- that, and worth an 1800 monster; a higher risk
                    -- setting weighs that removal more. The attacker may be
                    -- up to 1000 ATK below the attack-position threshold,
                    -- so a lower setting still means fewer such attacks.
                    local odds = min(100, div(a.attack * 100, 2 * UNSEEN))
                    if a.attack < 2000 - s.o.blind_risk * 20 then goto continue_j end
                    move.gain = div(div(odds * (UNSEEN + 400), 100) * s.o.blind_risk, 50) -
                        max(0, UNSEEN - a.attack) - P.exposed(s.b, i, dead)
                else
                    if a.attack < 3000 - s.o.blind_risk * 20 then goto continue_j end
                    move.gain = 100 + s.o.blind_risk * 3 - P.exposed(s.b, i, dead)
                end
            else
                local hits_j = (hits >> (j * 3)) & 7
                local def_pos = (e.flags & DEFENSE) ~= 0
                local e_imm = P.enemy_immune(s.b, i, j, hits_j) ~= 0
                -- Only "always" saves an attacker: the shields and the "attacked_by" ones are a defender's.
                local a_imm = (a.flags & IMMUNE) ~= 0
                local pierce = P.own_pierces(s.b, i, j) ~= 0
                local kills, lost, doomed_by_effect = 0, 0, 0
                diff = a.attack + P.StarBonus(a.star, e.star) - (def_pos and e.defense or e.attack) +
                    P.attack_edge(s.b, a, j)
                -- A "combat" effect that damages the AI for as much as its
                -- LP before the battle's damage kills it: never that attack.
                if s.o.effects ~= 0 and s.b.lp > 0 and P.fx_combat_damage(s.b, j) >= s.b.lp then
                    goto continue_j
                end
                -- A lost battle is still a play when what the attacker's
                -- destruction does wins the duel (a "destroyed" effect).
                doomed_by_effect = bool(s.o.effects ~= 0 and s.b.enemy_lp > 0 and
                    P.fx_destroyed_damage(s.b, i) >= s.b.enemy_lp) ~= 0 and 1 or 0
                if doomed_by_effect == 0 then
                    if diff < 0 or (diff == 0 and (def_pos or e_imm or (s.o.trades == 0 and not a_imm))) then goto continue_j end
                else
                    diff = max(diff, 0)
                end
                kills = bool((def_pos and diff > 0 or (not def_pos and diff >= 0)) and not e_imm) ~= 0 and 1 or 0
                -- A battle that destroys both: the winner is lost as in a trade.
                if ((a.flags | e.flags) & (DOOM | DOOM_SPARE)) ~= 0 then
                    local all = ((a.flags | e.flags) & DOOM) ~= 0
                    if all or not e_imm then kills = 1 end
                    lost = bool(all or not a_imm) ~= 0 and 1 or 0
                end
                move.damage = def_pos and (pierce and diff or 0) or diff
                if kills == 0 and move.damage <= 0 then
                    -- A 0-damage hit on an immune monster is only worthwhile when it strips
                    -- an N-hit shield and enough unused attackers remain to finish it this turn,
                    -- OR if the shield is persistent (copy/duel) and persistent_shield_attacks is enabled.
                    local shields = s.b.enemy_shields[j]
                    local need = shields - hits_j + 1
                    local avail = 0
                    local is_persistent = s.b.enemy_shield_reset[j] ~= RESET_TURN
                    if P.enemy_perm_immune(s.b, i, j) ~= 0 or shields <= hits_j then goto continue_j end
                    for k = 0, 4 do
                        local c = s.b.own[k]
                        local d
                        if monster(c) == 0 or (c.flags & USED) ~= 0 or (used & (1 << k)) ~= 0 then goto continue_k end
                        if P.enemy_perm_immune(s.b, k, j) ~= 0 then goto continue_k end
                        d = c.attack + P.StarBonus(c.star, e.star) - (def_pos and e.defense or e.attack) +
                            P.attack_edge(s.b, c, j)
                        if d > 0 or (d == 0 and not def_pos and
                            (s.o.trades ~= 0 or (c.flags & IMMUNE) ~= 0)) then
                            avail = avail + 1
                        end
                        ::continue_k::
                    end
                    if avail < need then
                        -- Cannot finish this monster in the current turn.
                        if not is_persistent or s.o.persistent_shield_attacks == 0 then goto continue_j end
                        -- When chipping persistent shields across turns, only attack if
                        -- the attacker takes zero recoil damage (diff >= 0, checked above).
                        -- Award high-priority progress gain (+500 minus risk) to wear down the shield.
                    end
                    move.removed = 0
                    move.lost = P.exposed(s.b, i, avail < need and dead or (dead | (1 << j)))   -- chipped, it stays
                    move.gain = (avail < need) and (500 - move.lost) or (-move.lost)
                else
                    local next_dead = kills ~= 0 and (dead | (1 << j)) or dead
                    move.removed = kills ~= 0 and value(e) + 400 or 0
                    -- A killed monster no longer burns or heals each draw:
                    -- the removal is worth what its draw step keeps costing
                    -- (or giving) the AI, once per turn it would survive.
                    if kills ~= 0 and s.o.effects ~= 0 then
                        move.removed = move.removed + P.fx_worth(s.b, s.o, P.plan_rules, 1, j, WHEN_DRAW)
                    end
                    move.lost = (lost ~= 0 or (diff == 0 and not a_imm)) and
                        value(a) + 400 + P.emptied(s.b, i, dead, kills ~= 0 and (1 << j) or 0) or
                        P.exposed(s.b, i, next_dead)
                    if doomed_by_effect ~= 0 then move.gain = move.gain + WIN end
                    move.gain = move.gain + move.damage * 4 + move.removed - move.lost
                end
            end
            out[n] = move
            n = n + 1
            ::continue_j::
        end
        ::continue::
    end
    -- Stable best-first ordering; a multi-hit target already in progress comes
    -- first so bounded continuation search finishes breaking its shield, and
    -- an economical attacker breaks ties.
    for i = 1, n - 1 do
        local v = out[i]
        local v_prog = bool(v.t >= 0 and ((hits >> (v.t * 3)) & 7) > 0) ~= 0 and 1 or 0
        j = i
        while j ~= 0 do
            local j_prog = bool(out[j-1].t >= 0 and ((hits >> (out[j-1].t * 3)) & 7) > 0) ~= 0 and 1 or 0
            if v_prog > j_prog or (v_prog == j_prog and (out[j-1].gain < v.gain or
                (out[j-1].gain == v.gain and s.b.own[out[j-1].a].attack > s.b.own[v.a].attack))) then
                out[j] = out[j-1]; j = j - 1
            else break end
        end
        out[j] = v
    end
    return n, out
end

function P.attack_search(s, used, dead, hits, damage, score, depth, first, walled)
    local n, i
    if s.nodes >= s.o.budget then return end
    s.nodes = s.nodes + 1
    local moves = {}
    n, moves = P.attack_options(s, used, dead, hits)
    -- All root alternatives, up to three promising continuations per node.
    if depth ~= 0 then n = min(n, 3) end
    for i = 0, n - 1 do
        local m = moves[i]
        local root = depth ~= 0 and first or m
        local next_damage = damage + m.damage
        local wins = bool(next_damage >= s.b.enemy_lp) ~= 0 and 1 or 0
        local next_score = score + m.gain
        local ranked = next_score + (wins ~= 0 and WIN or 0)
        -- A wall's attack counts only in a sequence that wins the duel; a move that gains nothing (a hit on an
        -- immune monster) never does.
        if (m.damage > 0 or m.removed > 0 or m.uncertain ~= 0 or m.gain > 0) and
            (wins ~= 0 or walled == 0 and m.walled == 0) and (ranked > s.best.score or
            (ranked == s.best.score and ranked > 0 and
            s.best.selection[9] ~= 0 and s.b.own[root.a].attack <
            s.b.own[s.best.selection[9]-1].attack)) then
            s.best.score = ranked
            s.best.result = 2
            s.best.selection[9] = root.a + 1
            s.best.selection[10] = (root.t < 0 and 58 or root.t + 56)
        end
        if m.uncertain == 0 and depth < 4 and next_damage < s.b.enemy_lp then
            P.attack_search(s, used | (1 << m.a), dead | (m.removed ~= 0 and (1 << m.t) or 0),
                          hits + (m.t < 0 and 0 or (1 << (m.t * 3))),
                          next_damage, next_score, depth + 1, root, walled | m.walled)
        end
    end
end

function P.attacks(b, o)
    local s = {b = b, o = o, best = new_decision(), nodes = 0}
    local first = {a = 0, t = 0, damage = 0, removed = 0, lost = 0, gain = 0, uncertain = 0, walled = 0}
    if b.pinned == 0 then P.attack_search(s, 0, 0, 0, 0, 0, 0, first, 0) end
    s.best.nodes = s.nodes
    return s.best
end

function P.stays(id)
    return bool(id == 380 or id == 374 or id == 67 or id == 713 or id == 217 or
                id == 364 or id == 1 or id == 392)
end

function P.terrain_delta(b, r, terrain)
    local score = 0
    for i = 0, 4 do
        if monster(b.own[i]) ~= 0 then score = score + r.terrain(b.own[i].type, terrain) - r.terrain(b.own[i].type, b.terrain) end
        if b.enemy[i].id > 0 then score = score - (r.terrain(b.enemy[i].type, terrain) - r.terrain(b.enemy[i].type, b.terrain)) end
    end
    return score
end

function P.removal_type(effect)
    if effect == 329 then return 0
    elseif effect == 653 then return 3
    elseif effect == 656 then return 2
    elseif effect == 660 then return 14
    elseif effect == 662 then return 9
    elseif effect == 663 then return 18
    elseif effect == 664 then return 12
    else return -1 end
end

-- What the opponent's next turn threatens: each monster's loss in its safer
-- stance (or the one it is held in after attacking), and, when every one
-- falls, the direct attacks of the enemies left over after one each; past
-- the AI's LP that is the duel.
function P.guarded(b)
    local loss, mine, falls, n, hit = 0, 0, 1, 0, 0
    local power = {}
    for i = 0, 4 do power[i] = 0 end
    if b.enemy_pinned ~= 0 then return 0 end
    for i = 0, 4 do
        if monster(b.own[i]) ~= 0 then
            local c = b.own[i]
            local up, down = P.safety_slot(b, i, 0), P.safety_slot(b, i, 1)
            local held
            if c.flags & USED ~= 0 then
                held = (c.flags & DEFENSE ~= 0) and down or up
            else
                held = min(up, down)
            end
            loss = loss + held
            mine = mine + 1
            if held == 0 then falls = 0 end
        end
    end
    for i = 0, 4 do
        if b.enemy[i].id ~= 0 then
            local p = b.enemy[i].id < 0 and UNSEEN or b.enemy[i].attack
            local j = n
            n = n + 1
            while j > 0 and power[j - 1] < p do
                power[j] = power[j - 1]
                j = j - 1
            end
            power[j] = p
        end
    end
    if falls ~= 0 then
        for i = mine, n - 1 do hit = hit + power[i] end
    end
    return loss + hit + bool(hit > 0 and hit >= b.lp) * (WIN // 2)
end

-- How many times an entry of a spell's or trap's "card_effects" is made: once, or for each face-up monster its "for_each"
-- counts. The game counts no face-down one either, so a hidden enemy is none.
local function counted(b, r, e)
    if e.each == EACH_NONE then return 1 end
    local n = 0
    for i = 0, 4 do
        if e.each ~= EACH_OPPONENT and (b.own[i].flags & DOWN) == 0 and P.meant(r, b.own[i], e.each_type, e.each_attribute) then n = n + 1 end
        if e.each ~= EACH_OWN and (b.enemy[i].flags & DOWN) == 0 and P.meant(r, b.enemy[i], e.each_type, e.each_attribute) then n = n + 1 end
    end
    return n
end

-- Whether a monster is of an entry's type and attribute (-1: any; a type below it is a mod's, `own_type`). What a hidden one is,
-- is not known: only an entry for all means it for certain.
function P.meant(r, c, type, attribute)
    if c.id == 0 then return false end
    if type == -1 and attribute < 0 then return true end
    return c.id > 0 and (type == -1 or c.type == type) and (attribute < 0 or r.attribute(c.id) == attribute)
end

-- What a mod's own effects of a spell or trap are worth to the side that plays it, in the terms of P.spell for the disc's:
-- `list` from 1 up, as `replaced` below reads it. Nil when there is something among them that is not known here, so that the
-- card stays set. Second: whether it makes the attacks better, and so goes before them.
function P.effects_worth(b, o, r, list, id)
    local score, first = 0, 0
    local hurt, healed = {[0] = 0, 0}, {[0] = 0, 0} -- the AI's side, the other
    local next, stronger
    for i = 1, #list do
        local e = list[i]
        local own = e.target == TARGET_OWN or e.target == TARGET_ALL
        local other = e.target == TARGET_OPPONENT or e.target == TARGET_ALL
        local worth = 0
        if not own and not other then return nil end
        if e.action == DO_DAMAGE or e.action == DO_HEAL then
            local sides = e.action == DO_DAMAGE and hurt or healed
            local amount = e.amount * counted(b, r, e)
            if e.conds ~= 0 then amount = div(amount, 2) end
            if own then sides[0] = sides[0] + amount end
            if other then sides[1] = sides[1] + amount end
        elseif e.action == DO_BOOST then
            local times = counted(b, r, e)
            if e.conds ~= 0 then times = 0 end -- it may come to nothing: no attack is planned on it
            next = next or copy_board(b)
            for side = 0, 1 do
                for j = 0, 4 do
                    local c = side == 0 and next.own[j] or next.enemy[j]
                    if (side == 0 and own or side == 1 and other) and P.meant(r, c, e.type, e.attribute) then
                        if c.id > 0 then
                            local was = value(c)
                            c.attack = clamp(c.attack + e.attack * times)
                            c.defense = clamp(c.defense + e.defense * times)
                            -- An own one's gain is kept; an enemy cut down is worth as much to destroy (P.spell's circle).
                            if side == 0 then worth = worth + value(c) - was
                            elseif value(c) > was then worth = worth - (value(c) - was)
                            else c.worth = c.worth + was - value(c) end
                        end
                    end
                end
            end
        elseif e.action == DO_DESTROY then
            for j = 0, 4 do
                if other and P.meant(r, b.enemy[j], e.type, e.attribute) then
                    worth = worth + (b.enemy[j].id < 0 and 1400 or value(b.enemy[j]) + 600)
                end
                if own and P.meant(r, b.own[j], e.type, e.attribute) then worth = worth - value(b.own[j]) - 600 end
            end
        elseif e.action == DO_MAGIC then
            local magic = r.card(e.card)
            local better
            if magic.effect == 0 then magic.effect = e.card end -- replaced itself: what is played is the disc's
            magic.type = 20
            worth, better = P.magic_worth(b, o, r, magic, id)
            if not worth then return nil end
            if better ~= 0 and e.conds == 0 then first = 1 end
        elseif e.action == DO_CHANGE_FIELD then
            worth = P.terrain_delta(b, r, e.card) * 2
        else
            return nil
        end
        if e.conds ~= 0 then worth = div(worth, 2) end
        score = score + worth
    end
    if hurt[1] > 0 then score = score + P.fx_damage(b.enemy_lp, hurt[1], 0) end
    if hurt[0] > 0 then score = score - P.fx_damage(b.lp, hurt[0], 0) end
    if healed[0] > 0 then score = score + P.fx_heal(b, 0, healed[0], 0) end
    if healed[1] > 0 then score = score - P.fx_heal(b, 1, healed[1], 0) end
    if next then
        local cheap = copy(o)
        cheap.budget = min(128, o.budget)
        stronger = P.attacks(next, cheap).score - P.attacks(b, cheap).score
        if stronger > 0 then first = 1 end
        score = score + stronger + P.guarded(b) - P.guarded(next)
    end
    return score, first
end

-- A card of the disc's among them, which the game plays as the disc has it. With the rest of the list it is played whether it is
-- good by itself or not: `within`, the card that has the list, asks for a loss as what it is. Nil for one that is not known.
function P.magic_worth(b, o, r, magic, id)
    local plain = copy(o)
    plain.card_effects, plain.within = 0, id
    local score, _, better, unknown = P.spell(b, plain, r, magic)
    if unknown then return nil end
    return score, better
end

-- Returns utility and an own-field target (equips only); first is set when
-- the value is a better attack sequence, so the card goes before the
-- attacks. Unknown effects (fourth) are left set, never speculatively activated. The
-- live game resolves all effects.
function P.spell(b, o, r, c)
    local score, target, first = 0, 0, 0
    local id = c.effect
    local i
    local type = P.removal_type(id)
    if id >= 343 and id <= 347 then
        local burn = {50, 100, 200, 500, 1000}
        local amount = burn[id - 342]
        -- Known reflection is actionable information, hidden traps are not.
        for i = 0, 4 do
            if b.enemy_back[i].id > 0 and b.enemy_back[i].effect == 687 then return 0, target, first end
        end
        return amount * 4 + bool(amount >= b.enemy_lp) * WIN, target, first
    end
    if id >= 338 and id <= 342 then
        local heal = {200, 500, 1000, 2000, 5000}
        for i = 0, 4 do
            if b.enemy_back[i].id > 0 and b.enemy_back[i].effect == 688 then return 0, target, first end
        end
        local amount = max(0, min(heal[id - 337], b.max_lp - b.lp))
        return amount * (b.lp < 2500 and 3 or 1), target, first
    end
    if id == 672 then return occupied(b.enemy_back) * 1600, target, first end
    if id >= 330 and id <= 335 then
        score = P.terrain_delta(b, r, id - 329) * 2
        return o.within and score or max(0, score), target, first
    end
    if id == 348 then return P.guarded(b), target, first end
    if id == 350 then
        for i = 0, 4 do if b.enemy[i].id < 0 then score = score + 500 end end
        return score, target, first
    end
    -- The disc's cards know a mod's types (below 0, `own_type`) as Dragon only: so Dragon Capture Jar takes them too.
    if id == 337 or id == 336 or id == 661 or type >= 0 then
        for i = 0, 4 do
            local e = b.enemy[i]
            if e.id ~= 0 then
                if id == 337 or id == 336 or
                    (e.id > 0 and (e.type == type or (type == 0 and e.type < 0) or (id == 661 and e.attack >= 1500))) then
                    score = score + (e.id < 0 and 1400 or value(e) + 600)
                end
            end
        end
        if id == 336 then
            local skipped_self = 0
            for i = 0, 4 do
                if b.own[i].id ~= 0 then score = score - (value(b.own[i]) + 600) end
                if b.enemy_back[i].id ~= 0 then score = score + 1000 end
                if b.back[i].id == (o.within or c.id) and skipped_self == 0 then skipped_self = 1
                else score = score - P.KeepValue(b.back[i]) end
            end
            if o.within then return score, target, first end
        end
        return max(0, score), target, first
    end
    if id == 349 or id == 669 then -- every visible enemy one level, or two, down
        local next = copy_board(b)
        local cheap = copy(o)
        local cut = id == 669 and b.shadow_spell or b.spellbinding
        cheap.budget = min(128, o.budget)
        for i = 0, 4 do
            if next.enemy[i].id > 0 then
                local was = value(next.enemy[i])
                next.enemy[i].attack = clamp(next.enemy[i].attack - cut)
                next.enemy[i].defense = clamp(next.enemy[i].defense - cut)
                next.enemy[i].worth = next.enemy[i].worth + (was - value(next.enemy[i]))
            end
        end
        local before = P.attacks(b, cheap).score
        local after = P.attacks(next, cheap).score
        first = bool(after > before)
        return max(0, after - before) + P.guarded(b) - P.guarded(next), target, first
    end
    if id == 320 then -- Stop Defense: only use when it improves our attack sequence.
        local next = copy_board(b)
        local cheap = copy(o)
        cheap.budget = min(128, o.budget)
        for i = 0, 4 do next.enemy[i].flags = next.enemy[i].flags & ~DEFENSE end
        local before = P.attacks(b, cheap)
        local after = P.attacks(next, cheap)
        first = bool(after.score > before.score)
        return max(0, after.score - before.score), target, first
    end
    if c.type == 23 then
        for i = 0, 4 do
            if monster(b.own[i]) ~= 0 and r.equip(c.id, b.own[i].id) ~= 0 then
                local next = copy_board(b)
                local cheap = copy(o)
                local bonus = id == 657 and 1000 or 500
                cheap.budget = min(128, o.budget)
                next.own[i].attack = clamp(next.own[i].attack + bonus)
                next.own[i].defense = clamp(next.own[i].defense + bonus)
                local gain = bonus + max(0, P.attacks(next, cheap).score - P.attacks(b, cheap).score)
                if gain > score then score = gain; target = i + 1 end
            end
        end
        first = bool(score > 0) -- the bonus helps any attack it comes before
        return score, target, first
    end
    if c.type == 22 and r.ritual(c.id) ~= 0 then return 2000, target, first end
    if o.card_effects == 1 and id == 0 and r.replaced then
        local list = r.replaced(c.id)
        if list then
            local worth, better = P.effects_worth(b, o, r, list, c.id)
            -- A trap waits to be sprung, which may never be.
            if worth and worth > 0 then
                if c.type == 21 then return max(1, div(worth, 2)), target, 0 end
                return worth, target, better
            end
        end
    end
    return 0, target, first, true
end

function P.PlanField(b, o, r, retail)
    local best = new_decision()
    local a
    local target, score, first, lead, draw = 0, 0, 0, 0, 0
    local i
    P.plan_rules = r
    if retail ~= nil and o.attacks == 0 and o.defense == 0 and o.spells == 0 then return retail end
    if retail ~= nil and retail.result == 2 then
        local slot = retail.selection[9]
        local is_attack = slot <= 5 and retail.selection[10] >= 56
        if (slot >= 6 and o.spells == 0) or (not is_attack and slot <= 5 and o.defense == 0) then return retail end
        if is_attack and o.attacks == 0 then best = copy(retail); best.score = 1 end
    end
    if o.attacks ~= 0 then best = P.attacks(b, o) end
    -- The draw step's effects are what the field gives its owner each turn
    -- (a burn monster, a heal that holds), the opponent's against it: they
    -- are added to whatever action leads, so they decide between plays of
    -- equal worth, and they count even when no attack is worth making.
    draw = 0
    if o.effects ~= 0 then
        for side = 0, 1 do
            for slot = 0, 4 do
                local n = side ~= 0 and b.enemy_fx_count[slot] or b.own_fx_count[slot]
                if n ~= 0 and (side ~= 0 and b.enemy[slot].id or b.own[slot].id) ~= 0 then
                    -- fx_worth is the effect's worth to its owner: the AI's own
                    -- add, the player's take away.
                    local w = P.fx_worth(b, o, r, side, slot, WHEN_DRAW)
                    draw = draw + (side ~= 0 and -w or w)
                end
            end
        end
    end
    lead = o.attacks ~= 0 and best.score or 0
    if o.spells ~= 0 then
        for i = 0, 4 do
            if b.back[i].id ~= 0 and b.back[i].flags & USED == 0 and not b.back[i].waits then
                local _score
                _score, target, first = P.spell(b, o, r, b.back[i])
                score = _score
                -- A card that makes the attacks better is worth those attacks and
                -- more: it is played before them, not after (an equip on a monster
                -- that has already attacked adds no damage).
                if first ~= 0 and lead > 0 and lead < WIN then score = score + lead end
                if score > best.score then
                    a = new_decision()
                    a.result = 2
                    a.score = score
                    a.nodes = best.nodes
                    a.selection[9] = i + 6
                    a.selection[10] = target ~= 0 and target or i + 6
                    best = a
                end
            end
        end
    end
    -- The draw step's worth, on whichever action leads: it decides between
    -- plays of equal worth. The wall-to-defense return below is the retail
    -- order's own fixed play, scored 0.
    if o.effects ~= 0 then best.score = best.score + draw end
    -- Without situational defense the retail order holds: a back-row card
    -- first, then its walls to defense before any attack (also when the
    -- planner played no card where the script would have).
    if o.defense == 0 and not (best.result ~= 0 and best.selection[9] >= 6) then
        for i = 0, 4 do
            if b.own[i].id ~= 0 and b.own[i].flags & USED == 0 and P.wall(b.own[i].effect) ~= 0 then
                a = new_decision()
                a.result = 2
                a.score = 0
                a.nodes = best.nodes
                a.selection[9] = i + 1
                a.selection[11] = 1
                return a
            end
        end
    end
    if best.result ~= 0 then return best end
    -- With attack planning, no attack worth making leaves the retail
    -- script's last rule: every unused monster to defense but the eight
    -- that stay (below). Without it, the retail attacks that would come
    -- first are unknown here, so the field phase ends.
    if retail ~= nil and o.defense == 0 and o.attacks == 0 then best.result = 3; return best end
    for i = 0, 4 do
        if b.own[i].id ~= 0 and b.own[i].flags & USED == 0 then
            local c = b.own[i]
            local down = P.safety_slot(b, i, 1)
            local up = P.safety_slot(b, i, 0)
            best.result = 2
            best.selection[9] = i + 1
            -- Equally safe (nothing visible can attack): the stronger stance,
            -- since what comes down next turn is unknown and a monster in
            -- defense still attacks (the game turns it first).
            if o.defense ~= 0 then
                best.selection[11] = bool(down < up or (down == up and c.defense > c.attack))
            else
                best.selection[11] = bool(P.stays(c.effect) == 0)
            end
            return best
        end
    end
    best.result = 3
    return best
end

function P.destination(b)
    local i, best = 0, 0
    for i = 0, 4 do
        if b.own[i].id == 0 then return i end
        if value(b.own[i]) < value(b.own[best]) then best = i end
    end
    return best
end

function P.consider_monster(s, card, count, field)
    card = copy_card(card)
    local dest = field >= 0 and field or P.destination(s.b)
    local identity = s.r.card(card.id)
    local choice
    local i, score, hit, old = 0, 0, 0, s.b.own[dest].id ~= 0 and value(s.b.own[dest]) or 0
    -- Field snapshots contain the selected star; output byte 7 is instead an index into the card's original pair. Re-establish that pair.
    card.star = identity.star
    card.star2 = identity.star2
    choice = s.o.guardian ~= 0 and P.ChooseStar(s.b, s.o, card, s.b.pinned) or 0
    if choice ~= 0 then card.star = card.star2 end
    for i = 0, 4 do
        if s.b.enemy[i].id > 0 and s.b.pinned == 0 then
            local e = s.b.enemy[i]
            local diff = card.attack + P.StarBonus(card.star, e.star) -
                ((e.flags & DEFENSE) ~= 0 and e.defense or e.attack) + P.attack_edge(s.b, card, i)
            if diff > 0 then
                local immune = bool((e.flags & IMMUNE) ~= 0 or s.b.enemy_shields[i] > 0)
                local damage = (bool((e.flags & DEFENSE) == 0) == 1 or (card.flags & PIERCE) ~= 0) and diff or 0
                if damage == 0 and (e.flags & DEFENSE) == 0 then damage = diff end
                hit = max(hit, (immune ~= 0 and 0 or div(value(e), 2)) + damage)
                if damage >= s.b.enemy_lp then hit = WIN end
            end
        end
    end
    if occupied(s.b.enemy) == 0 and s.b.pinned == 0 then
        hit = card.attack
        if card.attack >= s.b.enemy_lp then hit = hit + WIN end
    end
    score = value(card) - old + hit - div(min(P.safety(s.b, card, 0), P.safety(s.b, card, 1)), 2)
    -- What the summon does (a heal, a burn, a kill) and what the monster gives each draw after it: as if it were on the field already.
    if s.o.effects ~= 0 and s.r.effects ~= nil then
        local list = {}
        for k = 0, FX_MAX - 1 do list[k] = {when = 0, action = 0, target = 0, attack = 0, defense = 0, amount = 0, card = 0, each = 0, conds = 0} end
        local n = min(s.r.effects(card.id, list), FX_MAX) -- never past the list's room
        if n > 0 then -- else each of the three is worth nothing
            local next = copy_board(s.b)
            next.own[dest] = copy_card(card)
            next.own_fx, next.own_fx_count = {}, {}
            for k = 0, 4 do next.own_fx[k], next.own_fx_count[k] = s.b.own_fx[k], s.b.own_fx_count[k] end
            next.own_fx[dest], next.own_fx_count[dest] = list, n
            score = score + P.fx_worth(next, s.o, s.r, 0, dest, WHEN_SUMMON) + P.fx_worth(next, s.o, s.r, 0, dest, WHEN_DRAW)
            -- Set face down, the summon does not fire but the flip may, when the player attacks it: counted at the odds it is attacked.
            score = score + div(P.fx_worth(next, s.o, s.r, 0, dest, WHEN_FLIP), 2)
        end
    end
    score = score - s.o.material_cost * count
    for i = 0, count - 1 do score = score - div(P.KeepValue(s.b.hand[s.path[i]]), 12) end
    if s.best.result == 0 or score > s.best.score then
        s.best = {selection = {[0]=0,[1]=0,[2]=0,[3]=0,[4]=0,[5]=0,[6]=0,[7]=0,[8]=0,[9]=0,[10]=0,[11]=0}, result = 1, score = score, nodes = 0}
        for i = 0, count - 1 do s.best.selection[i] = s.path[i] + 11 end
        s.best.selection[6] = dest + 1
        s.best.selection[7] = choice
        s.best.selection[8] = bool(field < 0)
    end
end

function P.combine(s, a, b)
    local out = new_card()
    local id = s.r.fusion(a.id, b.id)
    if id ~= 0 then
        out = s.r.card(id)
        if s.o.effective ~= 0 then
            local bonus = s.r.terrain(out.type, s.b.terrain)
            out.attack = clamp(out.attack + bonus)
            out.defense = clamp(out.defense + bonus)
        end
    elseif monster(a) ~= 0 and b.type == 23 and s.r.equip(b.id, a.id) ~= 0 then
        out = copy_card(a)
        out.attack = clamp(out.attack + (b.effect == 657 and 1000 or 500))
        out.defense = clamp(out.defense + (b.effect == 657 and 1000 or 500))
    end
    return out
end

function P.fusion_search(s, card, used, count, field)
    local i
    if s.nodes >= s.o.budget or count >= s.o.materials or count >= 5 then return end
    for i = 0, s.b.hand_count - 1 do
        if s.nodes < s.o.budget and (used & (1 << i)) == 0 then
            local next
            s.nodes = s.nodes + 1
            next = P.combine(s, card, s.b.hand[i])
            if monster(next) == 0 then goto continue end
            s.path[count] = i
            P.consider_monster(s, next, count + 1, field)
            P.fusion_search(s, next, used | (1 << i), count + 1, field)
            ::continue::
        end
    end
end

function P.PlanHand(b, o, r)
    local s = {b = b, o = o, r = r, best = {selection = {[0]=0,[1]=0,[2]=0,[3]=0,[4]=0,[5]=0,[6]=0,[7]=0,[8]=0,[9]=0,[10]=0,[11]=0}, result = 0, score = 0, nodes = 0}, nodes = 0, path = {[0]=0,[1]=0,[2]=0,[3]=0,[4]=0}}
    local i, j, slot, target, score, immediate, first
    P.plan_rules = r
    -- Score every single-card option before spending the bounded fusion budget.
    for i = 0, b.hand_count - 1 do
        do
            local c = copy_card(b.hand[i])
            if c.id == 0 then goto continue end
            if monster(c) ~= 0 then
                if o.effective ~= 0 then
                    local bonus = r.terrain(c.type, b.terrain)
                    c.attack = clamp(c.attack + bonus)
                    c.defense = clamp(c.defense + bonus)
                end
                s.path[0] = i
                P.consider_monster(s, c, 1, -1)
            else
                slot = -1
                for j = 0, 4 do
                    if b.back[j].id == 0 then slot = j + 6; break end
                end
                if c.type == 22 and slot < 0 then goto continue end
                target = 0
                if o.spells ~= 0 then
                    local sc
                    sc, target, first = P.spell(b, o, r, c)
                    score = sc
                else
                    score = 0
                end
                -- Traps are reactive even when ai_effect gives them a useful tactical analogue: set them for the duel's trigger logic, never try to cast them as a Magic card.
                immediate = bool(score > 0 and c.type ~= 21 and c.type ~= 22)
                if score <= 0 then
                    if slot < 0 then goto continue end
                    score = c.type == 21 and 500 or 50
                end
                score = score - o.material_cost
                if s.best.result == 0 or score > s.best.score then
                    s.best = {selection = {[0]=0,[1]=0,[2]=0,[3]=0,[4]=0,[5]=0,[6]=0,[7]=0,[8]=0,[9]=0,[10]=0,[11]=0}, result = 1, score = score, nodes = 0}
                    s.best.selection[0] = i + 11
                    s.best.selection[6] = target ~= 0 and target or (slot < 0 and 6 or slot)
                    -- Rituals are set first: the field controller checks tributes.
                    s.best.selection[8] = bool(immediate == 0)
                    if c.type == 23 and immediate ~= 0 and target ~= 0 and o.guardian ~= 0 then
                        local equipped = copy_card(b.own[target - 1])
                        local identity = r.card(equipped.id)
                        local bonus = c.effect == 657 and 1000 or 500
                        equipped.attack = clamp(equipped.attack + bonus)
                        equipped.defense = clamp(equipped.defense + bonus)
                        equipped.star = identity.star
                        equipped.star2 = identity.star2
                        s.best.selection[7] = P.ChooseStar(b, o, equipped, b.pinned)
                    end
                end
            end
            ::continue::
        end
    end
    if o.fusion ~= 0 then
        -- Iterative material limits prevent one early seed consuming the whole budget before the other two-card combinations have been considered.
        local bounded = copy(o)
        local depth
        s.o = bounded
        P.bounded = bounded -- what ends the search before its budget does (`run`)
        depth = 2
        while depth <= o.materials and s.nodes < o.budget do
            bounded.materials = depth
            for i = 0, b.hand_count - 1 do
                do
                    if s.nodes >= o.budget then break end
                    local c = copy_card(b.hand[i])
                    if monster(c) == 0 then goto continue end
                    if o.effective ~= 0 then
                        local bonus = r.terrain(c.type, b.terrain)
                        c.attack = clamp(c.attack + bonus)
                        c.defense = clamp(c.defense + bonus)
                    end
                    s.path[0] = i
                    P.fusion_search(s, c, 1 << i, 1, -1)
                    ::continue::
                end
            end
            for i = 0, 4 do
                if s.nodes >= o.budget then break end
                if monster(b.own[i]) ~= 0 then
                    P.fusion_search(s, b.own[i], 0, 0, i)
                end
            end
            depth = depth + 1
        end
        s.o = o
    end
    s.best.nodes = s.nodes
    return s.best
end

-- ---- The game ---------------------------------------------------------------------------------------------------------------------
-- tests/pc/ai_hard_mode_adapter_test.c holds the places in the game's structures below to its headers.
local game = yfm.game
local host_log, host_setting = yfm.log, yfm.setting

local OBJECT_X, OBJECT_Y = 48, 50 -- DisplayObject.xy.s

-- Scratch buffers made once at load: they need no cards.
local bonus_buf = game.buffer(4)     -- Tables_TerrainBonus out (s32)
local effects_out = game.buffer(8) -- Cards_MonsterEffects out (pointer)
local fx_ex_out = game.buffer(8)     -- Cards_MonsterEffectsEx out (pointer)
local operand_buf = game.buffer(5)   -- 5-byte operand stream for search()

-- Constants from the headers (src/pc/cards/monster_effects.h and tables.h, src/game/ai.h and duel_card_stat_rules.h).
local AI_SCRIPT_MEMORY_COUNT = 20
local AI_OPPONENT_COUNT = 40
local MONSTER_WHEN_FACE_UP = 6
local MONSTER_DO_BATTLE_IMMUNITY = 6
local MONSTER_BATTLE_MOD_ALWAYS = 0
local MONSTER_BATTLE_MOD_AFTER_3_ATTACKS = 3
local MONSTER_DO_DESTROY_BOTH = 8
local TABLES_VALUE_SPELLBINDING = 3
local TABLES_VALUE_SHADOW_SPELL = 4
local CARD_TYPE_MAGIC, CARD_TYPE_TRAP = 20, 21

local CARD_STAT_VALUE_MASK = 0x1FF
local CARD_STAT_DEFENSE_SHIFT = 9
local CARD_STAT_SCALE = 10
local CARD_STAT_GUARDIAN_STAR_1_SHIFT = 22
local CARD_STAT_GUARDIAN_STAR_2_SHIFT = 18
local CARD_STAT_TYPE_SHIFT = 26
local CARD_STAT_TYPE_MASK = 0x1F

-- 0 is true in Lua: what the game answers as a condition goes through this.
local function yes(name, ...) return game.call(name, ...) ~= 0 end

-- ---- Strength: what the mods' "ai_levels" give each duelist (README.md) ----------------------------------------------------------

-- Every setting that a mod may give: its default (mod.json's), the least and the most, and the words for a choice.
local FIELDS = {
    hand_planning = {1, 0, 1}, effects = {1, 0, 1}, card_effects = {1, 0, 1}, fusion_search = {1, 0, 1}, guardian_stars = {1, 0, 1},
    attack_planning = {1, 0, 1}, defensive_positions = {1, 0, 1}, spell_timing = {1, 0, 1}, effective_stats = {1, 0, 1},
    equal_trades = {1, 0, 1}, persistent_shield_attacks = {1, 0, 1}, preserve_hand = {1, 0, 1}, blind_defense = {1, 0, 1},
    deck_access = {0, 0, 2, {original = 0, hand = 1, custom = 2}}, deck_window = {20, 5, 20},
    hidden_cards = {0, 0, 2, {original = 0, none = 1, all = 2}},
    fusion_materials = {4, 2, 5}, search_budget = {6000, 128, 20000}, blind_risk = {50, 0, 100}, material_cost = {150, 0, 1000},
    think_frames = {0, 0, 600}, think_share = {100, 10, 100}, trace = {0, 0, 1},
}
local WORDS = {beginner = 0, easy = 15, normal = 45, hard = 70, expert = 100}

-- The settings of a strength from 0 to 100. Nothing is left to the disc's table of the duelist, or two of one strength would
-- not play alike. Each step up is one thing more, and no two of the big ones (the cards seen, fusions, hidden cards) come at
-- once: a list of duelists with rising numbers has no sudden jump. What a stronger one has, it never loses again.
local function strength(n)
    local function from(least) return n >= least and 1 or 0 end
    return {
        hand_planning = 1, attack_planning = 1, defensive_positions = 1, spell_timing = 1, search_budget = 6000, blind_risk = 50,
        material_cost = 150, think_frames = 120, think_share = 100, deck_access = 2, deck_window = 5 + n * 15 // 100,
        effective_stats = from(5), blind_defense = from(10), fusion_search = from(15),
        fusion_materials = 2 + from(38) + from(62) + from(88),
        guardian_stars = from(28), equal_trades = from(33), effects = from(43), card_effects = from(43),
        persistent_shield_attacks = from(55), preserve_hand = from(68), hidden_cards = n >= 95 and 2 or 1,
    }
end

local function nearest(word, among)
    local names = {}
    for name in pairs(among) do names[#names + 1] = name end
    table.sort(names)
    return ("there is no '%s' (%s)"):format(word, table.concat(names, ", "))
end

-- One setting as a mod writes it: a number, true or false, or a choice's word. Nil and why when it is none.
local function given(key, value)
    local field = FIELDS[key]
    if not field then return nil, "there is no such setting" end
    if type(value) == "boolean" and field[2] == 0 and field[3] == 1 then return value and 1 or 0 end
    if type(value) == "string" and field[4] then
        local n = field[4][value:lower()]
        if n then return n end
        return nil, nearest(value, field[4])
    end
    if math.type(value) ~= "integer" then return nil, field[4] and "it takes a word or a number" or field[3] == 1 and "it takes true or false" or "it takes a number" end
    if value < field[2] or value > field[3] then return nil, ("%d is not from %d to %d"):format(value, field[2], field[3]) end
    return value
end

-- A duelist's entry: a word, a number from 0 to 100, or {"level": one of them, and single settings}. Gives what is set, or
-- nil; `say` is told of what is wrong, and the rest still counts.
local function read_level(value, say)
    local level = {name = "own settings", set = {}}
    local whole = value
    if type(value) == "table" then whole = value.level end
    if type(whole) == "string" and whole:lower() == "original" then
        level.name, level.original = "original", true
    elseif whole ~= nil then
        local n = type(whole) == "string" and WORDS[whole:lower()] or math.type(whole) == "integer" and whole
        if type(whole) == "string" and not n then
            say(nearest(whole, {beginner = 1, easy = 1, normal = 1, hard = 1, expert = 1, original = 1}))
        elseif not n or n < 0 or n > 100 then
            say("a level is a word or a number from 0 to 100")
        else
            level.name, level.set = tostring(whole):lower(), strength(n)
        end
        if type(value) ~= "table" and not (n and n >= 0 and n <= 100) then return nil end
    end
    if type(value) == "table" then
        local keys = {}
        for key in pairs(value) do if key ~= "level" then keys[#keys + 1] = tostring(key) end end
        table.sort(keys)
        if level.original and #keys > 0 then say("'original' is the disc's own AI and takes no settings") return level end
        local any = next(level.set) ~= nil
        for i = 1, #keys do
            local n, why = given(keys[i], value[keys[i]])
            if n then level.set[keys[i]] = n any = true
            else say(("%s: %s"):format(keys[i], why)) end
        end
        if not any and not level.original then return nil end
        -- A number of cards to see is meant to count.
        if value.deck_window and value.deck_access == nil and level.set.deck_window then level.set.deck_access = 2 end
    end
    return level
end

-- What the mods say of each duelist, by its number, and of `all`: lists in load order. Gathered once, as the manifests are what
-- they are until the game restarts or the editor saves one, and when the cards and the duelists are there, which they are not yet as the script starts.
-- Each is made into a level when it is needed or a few a frame, for a roster of hundreds.
local MOST_NAMES = 1000 -- of one mod: the game has room for 127 duelists, and the names have to be gone through in one frame
local entries, unread
local function gather()
    entries, unread = {}, {}
    if not yfm.manifests then return end
    for _, mod in ipairs(yfm.manifests("ai_levels")) do
        if type(mod.value) ~= "table" or mod.value[1] ~= nil then
            yfm.note('"ai_levels" is not an object', mod.id)
        else
            local names = {}
            for name in pairs(mod.value) do
                names[#names + 1] = name
                if #names > MOST_NAMES then
                    yfm.note(('"ai_levels" has more than %d names, and none of them counts'):format(MOST_NAMES), mod.id)
                    names = {}
                    break
                end
            end
            table.sort(names)
            for i = 1, #names do
                local name = names[i]
                local function say(text) yfm.note(('"ai_levels": %s: %s'):format(name, text), mod.id) end
                -- A mod's own duelist by its id alone, as in "decks".
                local id = name:lower() == "all" and "all" or yfm.duelists.find(mod.id .. ":" .. name) or yfm.duelists.find(name)
                if id then
                    local one = {value = mod.value[name], say = say}
                    entries[id] = entries[id] or {}
                    table.insert(entries[id], one)
                    unread[#unread + 1] = one
                else
                    unread[#unread + 1] = {say = say, nobody = true}
                end
            end
        end
    end
end
local function read(one)
    if not one.done then
        one.done = true
        if one.nobody then one.say("there is no such duelist") else one.level = read_level(one.value, one.say) end
    end
    return one.level
end
local at, edition = 1, nil
function frame() -- before the first duel: what is wrong is in the Mods window by then
    local now = game.call("Cards_Refreshes") -- another number once the editor's Save counts
    if now ~= edition then entries, edition = nil, now end
    if not entries then gather() at = 1 end
    for _ = 1, 8 do
        if not unread[at] then return end
        read(unread[at])
        at = at + 1
    end
end

-- The level of the duelist in play; nil for one that the mods say nothing about, or whose word is not to be taken. The last mod's
-- that has one.
local function level_in(list)
    for i = list and #list or 0, 1, -1 do
        local level = read(list[i])
        if level then return level end
    end
end
local function level_of(id)
    if not entries then gather() at = 1 end
    if next(entries) == nil or host_setting("levels", 1) == 0 then return nil end
    return level_in(entries[id]) or level_in(entries.all)
end

local function setting(key, fallback, low, high)
    local n = host_setting(key, fallback)
    -- What the player changed is the player's; what is as it came is the duelist's.
    if n == FIELDS[key][1] then
        local level = level_of(game.read("gDuel_bOpponentID", "s8"))
        n = level and level.set[key] or n
    end
    if n < low then return low end
    if n > high then return high end
    return n
end

-- Whether this mod plays for that duelist: by its level, else as the player has it.
local function plays(id)
    local level = level_of(id)
    if level then return not level.original end
    local others = host_setting("others", 0)
    if others ~= 0 then return others == 1 end
    return host_setting("on_for_others", 0) == 0 -- turned on by the player, for everybody, and not by the mods with levels
end

local function active()
    local side = game.read("gDuel_bActiveSide", "u8")
    if side >= 2 then return false end
    if game.read("gDuel_bSide0ControllerSelector", "s8", side) < 0 then return false end
    local opp = game.read("gDuel_bOpponentID", "s8")
    if opp < 1 or not plays(opp) then return false end
    local base = game.read("gAiScript_State", "pointer", 4)
    if base ~= game.address("gFile_StagingBuffer") and base ~= game.address("gAiScript_abFieldScript") then
        return false
    end
    return true
end

local function sees_hidden()
    local mode = setting("hidden_cards", 0, 0, 2)
    local id = game.read("gDuel_bOpponentID", "s8")
    if mode ~= 0 then return mode == 2 end
    if id >= AI_OPPONENT_COUNT then return (yfm.duelists.get(id) or {}).sight == true end -- a mod's: its base's, or its own "sight"
    return id == 8 or id == 15 or (id >= 35 and id <= 38)
end

local function options()
    local o = {}
    o.hand = setting("hand_planning", 1, 0, 1)
    o.fusion = setting("fusion_search", 1, 0, 1)
    o.guardian = setting("guardian_stars", 1, 0, 1)
    o.attacks = setting("attack_planning", 1, 0, 1)
    o.defense = setting("defensive_positions", 1, 0, 1)
    o.spells = setting("spell_timing", 1, 0, 1)
    o.effective = setting("effective_stats", 1, 0, 1)
    o.materials = setting("fusion_materials", 4, 2, 5)
    o.budget = setting("search_budget", 6000, 128, 20000)
    o.blind_risk = setting("blind_risk", 50, 0, 100)
    o.material_cost = setting("material_cost", 150, 0, 1000)
    o.trades = setting("equal_trades", 1, 0, 1)
    o.persistent_shield_attacks = setting("persistent_shield_attacks", 1, 0, 1)
    o.blind_defense = setting("blind_defense", 1, 0, 1)
    o.effects = setting("effects", 1, 0, 1)
    o.card_effects = setting("card_effects", 1, 0, 1)
    o.think_frames = setting("think_frames", 0, 0, 600)
    o.think_share = setting("think_share", 100, 10, 100)
    return o
end

local function actual_hand(side)
    local base = 32 * side + 26
    local n = 0
    for i = 0, 4 do
        if game.read("gDuel_aSideStates", "s8", base + i) >= 0 then n = n + 1 end
    end
    return n
end

local function available(side)
    local h = actual_hand(side)
    local left = 40 - game.read("gDuel_aSideStates", "u8", 32 * side + 24)
    if left < 0 then left = 0 end
    if left > 40 then left = 40 end
    -- The retail materializer's deck encoding starts at slot 16.
    if h < 5 then return h end
    return h + left
end

-- ---- search(): hide operand substitution -----------------------------------
local search_which = {}

local function search(which, hide_operand, dest_operand)
    local original = search_which[which]
    if not active() then return original() end
    local pc = game.read("gAiScript_State", "pointer", 8)
    local count = dest_operand + 1
    local operands = {}
    for i = 0, count - 1 do operands[i] = game.read(pc, "u8", i) end
    local reg = AI_SCRIPT_MEMORY_COUNT
    for r = 0, AI_SCRIPT_MEMORY_COUNT - 1 do
        local used = false
        for i = 0, count - 1 do if operands[i] == r then used = true end end
        if not used then reg = r break end
    end
    if reg == AI_SCRIPT_MEMORY_COUNT then return original() end
    local saved = game.read("gAiScript_aMemory", "s32", 4 * reg)
    operands[hide_operand] = reg
    game.write("gAiScript_aMemory", "s32", 4 * reg, sees_hidden() and 0 or 1)
    -- Store the temporary operand stream and repoint the cursor at it.
    for i = 0, count - 1 do game.write(operand_buf, "u8", i, operands[i]) end
    game.write("gAiScript_State", "pointer", 8, operand_buf)
    local ok, res = pcall(original)
    game.write("gAiScript_State", "pointer", 8, pc + count)
    game.write("gAiScript_aMemory", "s32", 4 * reg, saved)
    if not ok then error(res) end
    return res
end

-- ---- clear_tails(): drop retail target marks past a side's real hand ------
local function clear_tails()
    local side = game.read("gDuel_bActiveSide", "u8")
    for s = 0, 1 do
        local real = side ~ s
        local n = actual_hand(real)
        local left = 40 - game.read("gDuel_aSideStates", "u8", 32 * real + 24)
        if left > 0 and left <= 40 then n = n + left end
        for at = (11 + n + s * 55) * 12, (56 + s * 55) * 12 - 4, 4 do game.write("gDuel_aActiveCards", "u32", at, 0) end -- 12 bytes a card
    end
end

-- ---- card metadata --------------------------------------------------------
local function doom(action)
    if action == MONSTER_DO_DESTROY_BOTH then return DOOM end
    if action ~= 0 then return DOOM_SPARE end
    return 0
end

-- A type that a mod added ("card_types", from 24 up) is held as its number less 256. It is below the disc's so that what tells a
-- monster by its type finds one, and none of the disc's: the word of the card's stats has Dragon there.
local function own_type(type) return type > 23 and type - 256 or type end

local function card_info(id)
    local c = new_card()
    if not yes("Cards_Valid", id) then return c end
    local stats = game.read("gDuel_adwCardStats", "u32", 4 * (id - 1))
    c.id = id
    c.effect = game.call("Cards_EffectId", id)
    c.type = (stats >> CARD_STAT_TYPE_SHIFT) & CARD_STAT_TYPE_MASK
    if c.type == 0 then c.type = own_type(game.call("Cards_Type", id)) end
    -- A replacement Magic/Trap has data-defined behavior; plan it as retail
    -- only when the mod supplied an analogue (AiId > 0).
    if c.type == CARD_TYPE_MAGIC or c.type == CARD_TYPE_TRAP then
        local ai = game.call("Cards_AiId", id)
        c.effect = (ai > 0) and ai or 0
    end
    c.attack = (stats & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE
    c.defense = ((stats >> CARD_STAT_DEFENSE_SHIFT) & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE
    c.star = (stats >> CARD_STAT_GUARDIAN_STAR_1_SHIFT) & 15
    c.star2 = (stats >> CARD_STAT_GUARDIAN_STAR_2_SHIFT) & 15
    if c.type < CARD_TYPE_MAGIC then
        if game.call("MonsterEffects_BattleImmunity", -1, -id) < 0 then c.flags = c.flags | IMMUNE end
        if yes("MonsterEffects_HasPiercingDamage", -id, -1) then c.flags = c.flags | PIERCE end
        c.flags = c.flags | doom(game.call("MonsterEffects_DestroysBoth", -id))
    end
    return c
end

local function terrain(type, field)
    -- A mod's "terrain_bonus" first, as Duel_GetTerrainBoost asks it.
    if type < 20 then
        if yes("Tables_TerrainBonus", field, type & 255, bonus_buf) then return game.read(bonus_buf, "s32", 0) end
    end
    if type >= 0 and type < 20 and field >= 1 and field <= 6 then
        return game.read("gDuel_aTerrainBoost", "s8", type * 6 + (field - 1)) * CARD_STAT_SCALE
    end
    return 0
end

local function ritual(id) return game.call("Duel_CheckRitual", 0, id) end

-- A card's effects as the planner weighs them: only what the plan accounts
-- for, and no more entries than it has room for.
local function effects_of(id, out)
    if id <= 0 then return 0 end
    local n = game.call("Cards_MonsterEffects", id, effects_out)
    local effects = game.read(effects_out, "written")
    if effects == 0 then return 0 end
    game.call("Cards_MonsterEffectsEx", id, fx_ex_out)
    local effects_ex = game.read(fx_ex_out, "written")
    local count = 0
    local e = 0
    while e < n and count < FX_MAX do
        local h = out[count]
        local base = e * 20
        h.when = game.read(effects, "u8", base + 0)
        h.action = game.read(effects, "u8", base + 1)
        h.target = game.read(effects, "u8", base + 2)
        h.attack = game.read(effects, "s16", base + 8)
        h.defense = game.read(effects, "s16", base + 10)
        local amount = game.read(effects, "s32", base + 12)
        local card = game.read(effects, "u16", base + 6)
        -- A for_each amount depends on a count the board only partly has;
        -- an amount past a short is kept at its ends, never wrapped.
        if amount > 0x7fff then amount = 0x7fff
        elseif amount < -0x8000 then amount = -0x8000 end
        h.amount = amount
        h.each = game.read(effects, "u8", base + 16)
        if card > 0x7fff then card = 0x7fff end
        h.card = card
        h.conds = effects_ex ~= 0 and game.read(effects_ex, "u8", e * 86 + 12) or 0
        count = count + 1
        e = e + 1
    end
    return count
end

-- What a mod put in the place of a spell's or trap's effect ("card_effects" with "replace" and no "ai_effect"), in full and
-- from 1 up; false for any other card. The layout is monster_effects.h's MonsterEffect.
local function replaced(id)
    if id <= 0 or not yes("Cards_CardEffectsReplace", id) or game.call("Cards_AiId", id) > 0 then return false end
    local n = game.call("Cards_CardEffects", id, effects_out)
    local effects = game.read(effects_out, "written")
    if effects == 0 or n < 1 then return false end
    game.call("Cards_CardEffectsEx", id, fx_ex_out)
    local effects_ex = game.read(fx_ex_out, "written")
    local list = {}
    local function type_at(at) return own_type(game.read(effects, "u8", at)) end -- 255, any, is -1
    for i = 0, n - 1 do
        local at = i * 20
        list[i + 1] = {
            action = game.read(effects, "u8", at + 1), target = game.read(effects, "u8", at + 2), type = type_at(at + 3),
            attribute = game.read(effects, "s16", at + 4), card = game.read(effects, "u16", at + 6),
            attack = game.read(effects, "s16", at + 8), defense = game.read(effects, "s16", at + 10),
            amount = game.read(effects, "s32", at + 12), each = game.read(effects, "u8", at + 16), each_type = type_at(at + 17),
            each_attribute = game.read(effects, "s16", at + 18),
            conds = effects_ex ~= 0 and game.read(effects_ex, "u8", i * 86 + 12) or 0,
        }
    end
    return list
end

-- The plan asks the same of the game over and over: what it answered is kept for as long as one thought lasts.
local known = {}
local function forget() known = {card = {}, fusion = {}, equip = {}, terrain = {}, stars = {}, replaced = {}} end
forget()
local function pair(kept, name, a, b)
    local key = a << 16 | b
    local answer = kept[key]
    if not answer then
        answer = game.call(name, a, b)
        kept[key] = answer
    end
    return answer
end

local rules = {
    card = function(id)
        local c = known.card[id]
        if not c then
            c = card_info(id)
            known.card[id] = c
        end
        return copy_card(c)
    end,
    fusion = function(a, b) return pair(known.fusion, "Duel_CheckFusion", a, b) end,
    equip = function(a, b) return pair(known.equip, "Duel_CheckEquip", a, b) end,
    terrain = function(type, field)
        local key = type << 16 | field
        local answer = known.terrain[key]
        if not answer then
            answer = terrain(type, field)
            known.terrain[key] = answer
        end
        return answer
    end,
    ritual = ritual,
    effects = effects_of,
    replaced = function(id)
        local answer = known.replaced[id]
        if answer == nil then
            answer = replaced(id)
            known.replaced[id] = answer
        end
        return answer
    end,
    attribute = function(id) return (yfm.cards.get(id) or {}).attribute end,
}

-- ---- snapshots ------------------------------------------------------------
local function new_effect()
    return {when = 0, action = 0, target = 0, attack = 0, defense = 0, amount = 0, card = 0, each = 0, conds = 0}
end

local function snapshot(index, effective, secret)
    local base = index * 12
    local card_id = game.read("gDuel_aActiveCards", "s16", base)
    local flags = game.read("gDuel_aActiveCards", "u16", base + 6)
    local c = new_card()
    if card_id == 0 then return c end
    -- Redact before looking up metadata, including custom effect identities.
    if secret ~= 0 and not sees_hidden() and (flags & DOWN) ~= 0 then
        c.id = -1
        c.flags = flags & (USED | DOWN | DEFENSE)
        c.type = index >= 61 and 21 or 0
        return c
    end
    c = card_info(card_id)
    c.flags = (c.flags & (IMMUNE | PIERCE | DOOM | DOOM_SPARE)) | (flags & (USED | DOWN | DEFENSE))
    if effective ~= 0 then
        c.attack = game.read("gDuel_aActiveCards", "u16", base + 2)
        c.defense = game.read("gDuel_aActiveCards", "u16", base + 4)
    end
    c.star = game.read("gDuel_aActiveCards", "s8", base + 9)
    return c
end

local function card_shield_reset(card_id)
    if card_id <= 0 then return RESET_TURN end
    local n = game.call("Cards_MonsterEffects", card_id, effects_out)
    local effects = game.read(effects_out, "written")
    game.call("Cards_MonsterEffectsEx", card_id, fx_ex_out)
    local effects_ex = game.read(fx_ex_out, "written")
    for e = 0, n - 1 do
        local eb = e * 20
        local ex = effects_ex ~= 0 and (e * 86) or nil
        local when = game.read(effects, "u8", eb + 0)
        local action = game.read(effects, "u8", eb + 1)
        if when == MONSTER_WHEN_FACE_UP and action == MONSTER_DO_BATTLE_IMMUNITY and ex then
            local mod = game.read(effects_ex, "u8", ex + 0)
            local reset = game.read(effects_ex, "u8", ex + 1)
            if mod ~= MONSTER_BATTLE_MOD_ALWAYS and mod <= MONSTER_BATTLE_MOD_AFTER_3_ATTACKS then
                return reset
            end
        end
    end
    return RESET_TURN
end

-- ---- window(): hand search count ------------------------------------------
local window_original

local function window()
    if not active() then return window_original() end
    local mode = setting("deck_access", 0, 0, 2)
    local n
    if mode == 1 then n = 5
    elseif mode == 2 then n = setting("deck_window", 20, 5, 20)
    else n = window_original() end
    if n < 0 then n = 0 end
    if n > 20 then n = 20 end -- HM_HAND == 20
    local side = game.read("gDuel_bActiveSide", "u8")
    local avail = available(side)
    if n > avail then n = avail end
    return n
end

-- ---- board ----------------------------------------------------------------
local function new_fx_row()
    local row = {}
    for i = 0, 4 do
        local r = {}
        for j = 0, 7 do r[j] = new_effect() end
        row[i] = r
    end
    return row
end
local function five_cards()
    local r = {}
    for i = 0, 4 do r[i] = new_card() end
    return r
end
local function five_zero()
    local r = {}
    for i = 0, 4 do r[i] = 0 end
    return r
end
local function matrix3()
    local m = {}
    for i = 0, 4 do
        m[i] = {}
        for j = 0, 4 do m[i][j] = {[0] = 0, [1] = 0} end
    end
    return m
end

local function board(o)
    local b = {}
    b.own = five_cards()
    b.enemy = five_cards()
    b.back = five_cards()
    b.enemy_back = five_cards()
    b.hand = five_cards()
    for i = 5, 19 do b.hand[i] = new_card() end
    b.hand_count = game.call("Ai_GetHandSearchCount") -- through our own hook, below
    b.lp = 0
    b.max_lp = 0
    b.enemy_lp = 0
    b.pinned = 0
    b.enemy_pinned = 0
    b.terrain = 0
    b.spellbinding = 0
    b.shadow_spell = 0
    b.own_fx = new_fx_row()
    b.enemy_fx = new_fx_row()
    b.own_fx_count = five_zero()
    b.enemy_fx_count = five_zero()
    b.enemy_immune = five_zero()
    b.enemy_shields = five_zero()
    b.enemy_shield_reset = five_zero()
    b.own_pierce = five_zero()
    b.own_immune = five_zero()
    b.own_shields = five_zero()
    b.own_shield_reset = five_zero()
    b.enemy_pierce = five_zero()
    b.edge = matrix3()
    b.hit = matrix3()

    local side = game.read("gDuel_bActiveSide", "u8")
    local other = side ~ 1

    -- Added fields borrow a retail terrain package for the renderer;
    -- planning must score their logical field, as Duel_GetTerrainBoost does.
    local fields_active = game.call("Fields_Active")
    if fields_active >= 0 then b.terrain = fields_active
    else b.terrain = game.read("gDuel_bTerrain", "u8") end
    b.spellbinding = game.call("Tables_Value", TABLES_VALUE_SPELLBINDING, 500)
    b.shadow_spell = game.call("Tables_Value", TABLES_VALUE_SHADOW_SPELL, 1000)
    local sb = 32 * side
    b.lp = game.read("gDuel_aSideStates", "u16", sb + 20)
    b.max_lp = game.read("gDuel_aSideStates", "u16", sb + 22)
    b.enemy_lp = game.read("gDuel_aSideStates", "u16", 32 * other + 20)
    b.pinned = game.read("gDuel_aSideStates", "u8", sb + 25) ~= 0 and 1 or 0
    -- The opponent's count drops at the start of its own turn, so at 1 it
    -- attacks again on its next turn.
    b.enemy_pinned = game.read("gDuel_aSideStates", "u8", 32 * other + 25) > 1 and 1 or 0

    for i = 0, 4 do
        b.own[i] = snapshot(1 + i, o.effective, 0)
        if b.own[i].id ~= 0 then b.own[i].zone = i + 1 end
        b.enemy[i] = snapshot(56 + i, o.effective, 1)
        b.back[i] = snapshot(6 + i, o.effective, 0)
        b.back[i].waits = b.back[i].type == CARD_TYPE_TRAP or nil -- set is all that is done with it: the duel springs it
        b.enemy_back[i] = snapshot(61 + i, o.effective, 1)
    end

    -- A face-down monster is not summoned yet; a hidden enemy gets none
    -- either. Battle immunity and piercing of each monster against all, then
    -- each pair.
    for i = 0, 4 do
        local own_rec = side * 15 + 5 + i
        local enemy_rec = other * 15 + 5 + i
        if o.effects ~= 0 then
            if b.own[i].id > 0 and (b.own[i].flags & DOWN) == 0 then
                b.own_fx_count[i] = rules.effects(b.own[i].id, b.own_fx[i])
            end
            if b.enemy[i].id > 0 and (b.enemy[i].flags & DOWN) == 0 then
                b.enemy_fx_count[i] = rules.effects(b.enemy[i].id, b.enemy_fx[i])
            end
        end
        if b.own[i].id > 0 then
            local imm = game.call("MonsterEffects_BattleImmunity", -1, own_rec)
            if imm < 0 then b.own[i].flags = b.own[i].flags | IMMUNE
            elseif imm > 0 then
                b.own_shields[i] = imm
                b.own_shield_reset[i] = card_shield_reset(b.own[i].id)
            end
            if yes("MonsterEffects_HasPiercingDamage", own_rec, -1) then
                b.own[i].flags = b.own[i].flags | PIERCE
            end
            b.own[i].flags = b.own[i].flags | doom(game.call("MonsterEffects_DestroysBoth", own_rec))
        end
        if b.enemy[i].id > 0 then
            local imm = game.call("MonsterEffects_BattleImmunity", -1, enemy_rec)
            if imm < 0 then b.enemy[i].flags = b.enemy[i].flags | IMMUNE
            elseif imm > 0 then
                b.enemy_shields[i] = imm
                b.enemy_shield_reset[i] = card_shield_reset(b.enemy[i].id)
            end
            if yes("MonsterEffects_HasPiercingDamage", enemy_rec, -1) then
                b.enemy[i].flags = b.enemy[i].flags | PIERCE
            end
            b.enemy[i].flags = b.enemy[i].flags | doom(game.call("MonsterEffects_DestroysBoth", enemy_rec))
        end
        for j = 0, 4 do
            local e_rec = other * 15 + 5 + j
            if b.own[i].id > 0 and b.enemy[j].id > 0 then
                if game.call("MonsterEffects_BattleImmunity", own_rec, e_rec) < 0 then
                    b.enemy_immune[j] = b.enemy_immune[j] | (1 << i)
                end
                if yes("MonsterEffects_HasPiercingDamage", own_rec, e_rec) then
                    b.own_pierce[i] = b.own_pierce[i] | (1 << j)
                end
                if game.call("MonsterEffects_BattleImmunity", e_rec, own_rec) < 0 then
                    b.own_immune[i] = b.own_immune[i] | (1 << j)
                end
                if yes("MonsterEffects_HasPiercingDamage", e_rec, own_rec) then
                    b.enemy_pierce[j] = b.enemy_pierce[j] | (1 << i)
                end
            end
        end
    end

    -- The combat boosts each monster puts on the one it battles, as the game
    -- foresees them; not for a hidden enemy, nor on printed stats.
    if o.effective ~= 0 then
        for i = 0, 4 do
            for j = 0, 4 do
                if b.own[i].id > 0 and b.enemy[j].id > 0 then
                    for d = 0, 1 do
                        b.edge[i][j][d] = game.call("MonsterEffects_AiBattleEdge", 1 + i, 56 + j, d)
                        b.hit[j][i][d] = game.call("MonsterEffects_AiBattleEdge", 56 + j, 1 + i, d)
                    end
                end
            end
        end
    end
    for i = 0, b.hand_count - 1 do
        b.hand[i] = card_info(game.read("gDuel_aActiveCards", "s16", (11 + i) * 12))
    end
    return b
end

-- ---- initialise / retail_star ---------------------------------------------
local run_original
local plan -- the thought under way: whose phase it is, `stop` to end it, and its decision once there is one
local function forget_plan()
    if plan then plan.stop() end
    plan = nil
end
local init_original
local function initialize(script)
    forget_plan() -- a thought cut short leaves nothing
    init_original(script)
    if active() then clear_tails() end
end

-- Recompute the guardian star the retail hand materialization chose, for a
-- mod card whose effect identity differs from retail's.
local function retail_star(b, o)
    local dest = game.read("gAi_Selection", "u8", 6)
    local sel8 = game.read("gAi_Selection", "u8", 8)
    local id = 0
    if dest >= 1 and dest <= 5 and sel8 == 0 then id = b.own[dest - 1].id end
    for i = 0, 4 do
        if game.read("gAi_Selection", "u8", i) == 0 then break end
        local slot = game.read("gAi_Selection", "u8", i) - 11
        if slot < 0 or slot >= b.hand_count then return end
        if id == 0 then
            id = b.hand[slot].id
        else
            local next_ = rules.fusion(id, b.hand[slot].id)
            if next_ ~= 0 then id = next_
            elseif rules.equip(b.hand[slot].id, id) == 0 then return end
        end
    end
    local c = card_info(id)
    if c.id ~= 0 and c.type < 20 then
        game.write("gAi_Selection", "u8", 7, P.ChooseStar(b, o, c, b.pinned))
    end
end

-- ---- run(): plan the pending selection ------------------------------------
-- A thought is a work (yfm.work): a part of it each frame, so that a phone keeps its frames, and the same frames in every run. The
-- game asks again the next frame for as long as the answer is 0. One lost to a loaded state begins again.
function reset() plan = nil end

-- A thought that is to take less of each frame leaves the rest of it out: looked at in what every step of the two searches calls.
-- The whole of it is the plain functions, and costs nothing. It is a part of what this frame gives, which is less than WORK while
-- other scripts have works too, and never so little that the thought stands still.
local WORK = 25000 -- the instructions of a frame (notes/modding.md, "Long work")
local LEAST = WORK // 10
local PACING = 16 -- what looking costs a step, which is none of the thought
local combine, attack_options = P.combine, P.attack_options
local function pace(this, share)
    P.combine, P.attack_options = combine, attack_options
    if share >= 100 then return end
    local last, rest = 0, 0
    local function paced(step)
        return function(...)
            local left = yfm.left()
            if left > last then rest = left - max(left * share // 100, min(left, LEAST)) end -- it only falls within a frame
            last = left
            if left <= rest then
                last = 0
                coroutine.yield()
            end
            this.pacing = this.pacing + PACING
            return step(...)
        end
    end
    P.combine, P.attack_options = paced(combine), paced(attack_options)
end

local function run()
    if not active() then return run_original() end
    if plan then
        plan.frames = plan.frames + 1
        -- Long enough: the best found so far. Counted in whole frames of work, so that it thinks as far with a part of each, down
        -- to LEAST; where many works leave it less than that it comes to an end all the same.
        local most = plan.options.think_frames
        if most > 0 and not plan.over and
            (yfm.worked() - plan.before - plan.pacing >= most * WORK or plan.frames >= most * 12) then
            plan.over = true
            plan.options.budget = 0
            if P.bounded then P.bounded.budget = 0 end
        end
        if not plan.decision then return 0 end
        local done = plan
        plan = nil
        return P.decide(done.decision, done.hand)
    end
    local o = options()
    local hand = game.read("gAiScript_State", "pointer", 4) == game.address("gFile_StagingBuffer")
    local retail = new_decision()
    local fallback = false
    if (hand and o.hand == 0) or ((not hand) and (o.attacks == 0 or o.defense == 0 or o.spells == 0)) then
        retail.result = run_original()
        if not retail.result or retail.result == 0 then return 0 end
        for i = 0, 11 do retail.selection[i] = game.read("gAi_Selection", "u8", i) end
        fallback = true
        -- The script stands past the command that answered. The thought below takes frames, and one cut short (a state loaded, the
        -- mod turned off) has it asked again: back at that command, it gives the same answer.
        game.write("gAiScript_State", "pointer", 8, game.read("gAiScript_State", "pointer", 12))
        -- Discard temporary target marks left by the retail interpreter.
        game.call("Ai_RefreshBoardSnapshot")
        clear_tails()
    end
    forget()
    local b = board(o)
    if hand and o.hand == 0 then
        if o.guardian ~= 0 then retail_star(b, o) end
        for i = 0, 11 do retail.selection[i] = game.read("gAi_Selection", "u8", i) end
        return P.decide(retail, hand)
    end
    local this = {hand = hand, options = o, frames = 0, before = yfm.worked(), pacing = 0}
    plan, P.s_fx_depth, P.bounded = this, 0, nil
    pace(this, o.think_share)
    this.stop = yfm.work(function()
        if hand then return P.PlanHand(b, o, rules) end
        return P.PlanField(b, o, rules, fallback and retail or nil)
    end, function(decision) this.decision = decision end)
    return 0
end

function P.decide(d, hand)
    if d.result == 0 then return run_original() end
    for i = 0, 11 do game.write("gAi_Selection", "u8", i, d.selection[i]) end
    if setting("trace", 0, 0, 1) ~= 0 then
        local id = game.read("gDuel_bOpponentID", "s8")
        local level = level_of(id)
        host_log("opponent=%d phase=%s result=%d card=%d target=%d defense=%d score=%d nodes=%d%s",
            id, hand and "hand" or "field", d.result,
            hand and d.selection[0] or d.selection[9], hand and d.selection[6] or d.selection[10],
            hand and 0 or d.selection[11], d.score, d.nodes, level and " level=" .. level.name or "")
    end
    return d.result
end

-- ---- swap_selection(): least-valuable swap within the side's deck --------
local swap_original
local function swap_selection()
    if not active() or setting("preserve_hand", 1, 0, 1) == 0 then return swap_original() end
    local side = game.read("gDuel_bActiveSide", "u8")
    local pstate = game.read("gDuel_pActiveSideState", "pointer")
    local held = {}
    for i = 0, 4 do held[i] = game.read(pstate, "s8", 26 + i) end
    for i = 0, 4 do
        local slot = game.read("gAi_Selection", "u8", i)
        if slot == 0 then break end
        if slot >= 11 and slot < 16 then held[slot - 11] = -1 end
    end
    for i = 0, 4 do
        local slot = game.read("gAi_Selection", "u8", i)
        if slot == 0 then break end
        if slot >= 16 then
            local avail = available(side)
            if slot >= 11 + avail then return end
            local index = game.read("gDuel_aActiveCards", "u8", slot * 12 + 11)
            if index < side * 40 or index >= side * 40 + 40 then return end
            local chosen = -1
            for j = 0, 4 do
                local h = held[j]
                if h >= side * 40 and h < side * 40 + 40 then
                    if chosen < 0 then
                        chosen = j
                    else
                        local hv = P.KeepValue(card_info(game.read("gDuel_aDeckCardRecords", "u16", 6 * h + 0)))
                        local cv = P.KeepValue(card_info(game.read("gDuel_aDeckCardRecords", "u16", 6 * held[chosen] + 0)))
                        if hv < cv then chosen = j end
                    end
                end
            end
            if chosen < 0 then return end
            local ra = 6 * held[chosen]
            local rb = 6 * index
            -- Swap deck_index, then the whole 6-byte records.
            local v1 = game.read("gDuel_aDeckCardRecords", "u8", ra + 2)
            local v2 = game.read("gDuel_aDeckCardRecords", "u8", rb + 2)
            game.write("gDuel_aDeckCardRecords", "u8", ra + 2, v2)
            game.write("gDuel_aDeckCardRecords", "u8", rb + 2, v1)
            for k = 0, 5 do
                local ba = game.read("gDuel_aDeckCardRecords", "u8", ra + k)
                local bb = game.read("gDuel_aDeckCardRecords", "u8", rb + k)
                game.write("gDuel_aDeckCardRecords", "u8", ra + k, bb)
                game.write("gDuel_aDeckCardRecords", "u8", rb + k, ba)
            end
            local record = game.read("gDuel_abHandCardRecordIndices", "u8", chosen + side * 5)
            -- Remember the old display object's position before replacing it.
            local oldslot = 12 * chosen
            local old = game.read("gDuelHand_aSlots", "pointer", oldslot + 0)
            local ox = game.read(old, "s16", OBJECT_X)
            local oy = game.read(old, "s16", OBJECT_Y)
            local deck_index = game.read("gDuel_aDeckCardRecords", "u8", ra + 2)
            -- A player's card in the opponent's hand (a mod's doing): DUEL_HELD_DECK_NUMBER (duel_scene.h).
            game.call("Duel_SetupCardRecord", record, record >= 15 and deck_index < 40 and deck_index | 0x100 or deck_index)
            local rec = game.address("gDuel_aCardRecords") + record * 28
            local newobj = game.call("Duel_CreateHandCardDisplayObject", rec, ox, oy)
            game.write("gDuelHand_aSlots", "pointer", oldslot + 0, newobj)
            game.call("DisplayObject_ReleaseIfPresent", old)
            game.write(pstate, "s8", 26 + chosen, deck_index)
            game.write("gAi_Selection", "u8", i, chosen + 11)
            held[chosen] = -1
        end
    end
end

-- ---- init -----------------------------------------------------------------
function P.Init()
    P.StarMatchup = function(a, d)
        local answer = known.stars[a << 4 | d]
        if not answer then
            answer = game.call("Duel_CalcGuardianStarMatchup", a, d)
            known.stars[a << 4 | d] = answer
        end
        return answer
    end
    game.hook("AiScript_Init", function(original, script)
        init_original = original
        return initialize(script)
    end)
    game.hook("AiScript_Run", function(original)
        run_original = original
        return run()
    end)
    game.hook("Ai_GetHandSearchCount", function(original)
        window_original = original
        return window()
    end)
    game.hook("Duel_ApplyAiHandSelection", function(original)
        swap_original = original
        return swap_selection()
    end)
    local names = {
        [0] = "AiScript_FindStrongest",
        [1] = "AiScript_FindWeakest",
        [2] = "AiScript_FindCard",
        [3] = "AiScript_MatchType",
        [4] = "AiScript_FindDefenseStopper",
    }
    local args = {[0] = {2, 4}, [1] = {2, 4}, [2] = {2, 3}, [3] = {2, 4}, [4] = {0, 1}}
    for which = 0, 4 do
        local hide, dest = args[which][1], args[which][2]
        game.hook(names[which], function(original)
            search_which[which] = original
            return search(which, hide, dest)
        end)
    end
end

P.Init()

-- For the tests (tests/pc/ai_hard_script.h).
P.options, P.board, P.card_info, P.snapshot, P.rules, P.forget = options, board, card_info, snapshot, rules, forget
P.FIELDS, P.WORDS, P.strength, P.read_level, P.plays = FIELDS, WORDS, strength, read_level, plays
P.forget_levels = function() entries = nil end
return P
