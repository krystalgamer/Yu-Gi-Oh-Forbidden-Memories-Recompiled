-- Weighted pools, worked out exactly as the port does (src/pc/cards/tables.c: scale() and apply()), so the
-- editor's pools, its Normalize button and the edits it writes all come out as the game will have them.
-- Ported from tools/pc/fm_editor/pools.py; tests/pc/editor_pools_test.lua checks it against Python.
local Pools = {}
Pools.TOTAL = 2048

local MIN_CARDS = 14                -- a deck holds 40 cards, at most 3 of each

local function count(t)
    local n = 0
    for _ in pairs(t) do n = n + 1 end
    return n
end

local function copy(t)
    local out = {}
    for key, value in pairs(t) do out[key] = value end
    return out
end

local function keys(t)
    local out = {}
    for key in pairs(t) do out[#out + 1] = key end
    return out
end

-- Scale the chosen cards' weights so they add up to `target`: each its share rounded down, the rest one
-- each to the largest remainders, the lower id first between equals. False when there is nothing to scale.
local function scale(weights, chosen, target)
    local cards = {}
    for _, cid in ipairs(chosen) do
        if (weights[cid] or 0) ~= 0 then cards[#cards + 1] = cid end
    end
    table.sort(cards)
    local total = 0
    for _, cid in ipairs(cards) do total = total + weights[cid] end
    if total == 0 then return target == 0 end
    local given, shares = 0, {}
    for _, cid in ipairs(cards) do
        local part = weights[cid] * target
        weights[cid] = part // total
        given = given + weights[cid]
        shares[#shares + 1] = {remainder = -(part % total), cid = cid}
    end
    table.sort(shares, function(a, b)
        if a.remainder ~= b.remainder then return a.remainder < b.remainder end
        return a.cid < b.cid
    end)
    for _, share in ipairs(shares) do
        if given >= target then break end
        weights[share.cid] = weights[share.cid] + 1
        given = given + 1
    end
    return true
end

-- One mod's edit ({card: weight}, "replace") of a pool: the pool after it, or nil when the port would
-- refuse it and keep the pool as it was.
function Pools.apply(pool, listed, replace, deck)
    local weights = replace and {} or copy(pool)
    local given = 0
    for cid, weight in pairs(listed) do
        weights[cid] = weight
        given = given + weight
    end
    local rest = 0
    for cid, weight in pairs(weights) do
        if listed[cid] == nil then rest = rest + weight end
    end
    if given >= Pools.TOTAL or rest == 0 then
        local kept = {}
        for cid, weight in pairs(weights) do
            if listed[cid] ~= nil then kept[cid] = weight end
        end
        weights = kept
        if not scale(weights, keys(weights), Pools.TOTAL) or given == 0 then return nil end
    else
        local others = {}
        for cid in pairs(weights) do
            if listed[cid] == nil then others[#others + 1] = cid end
        end
        if not scale(weights, others, Pools.TOTAL - given) then return nil end
    end
    local out = {}
    for cid, weight in pairs(weights) do
        if weight ~= 0 then out[cid] = weight end
    end
    if deck and count(out) < MIN_CARDS then return nil end
    return out
end

-- Two pools are the same when they hold the same weights (a missing card is no weight).
function Pools.same(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return a == b end
    for cid, weight in pairs(a) do
        if b[cid] ~= weight then return false end
    end
    for cid in pairs(b) do
        if a[cid] == nil then return false end
    end
    return true
end

function Pools.total(pool)
    local total = 0
    for _, weight in pairs(pool) do total = total + weight end
    return total
end

local function without_zeros(pool)
    local out = {}
    for cid, weight in pairs(pool) do
        if weight ~= 0 then out[cid] = weight end
    end
    return out
end

-- A pool scaled to 2048, as the game scales one after an edit that listed cards: nil when it has nothing to scale.
function Pools.scaled(pool)
    local weights = copy(pool)
    if not scale(weights, keys(weights), Pools.TOTAL) then return nil end
    return without_zeros(weights)
end

-- The shortest edit (listed weights, replace) that turns the retail pool into the edited one in the port, or
-- nil when they are the same. Changed cards alone do it when the edited pool adds up to 2048; if that does
-- not come out exact, the whole pool is written with "replace".
-- `touched` ({card = true}, may be nil) are the cards the author edited: an edit of just those is theirs, and is the
-- answer when it comes out exact. Others can do it as well or shorter, but would name cards nobody touched.
function Pools.edit_for(retail, edited, deck, touched)
    edited = without_zeros(edited)
    if Pools.same(edited, without_zeros(retail)) then return nil end
    local theirs = {}
    for cid in pairs(touched or {}) do
        if (edited[cid] or 0) ~= 0 or (retail[cid] or 0) ~= 0 then theirs[cid] = edited[cid] or 0 end
    end
    if next(theirs) ~= nil and Pools.same(Pools.apply(retail, theirs, false, deck), edited) then return theirs, false end
    local best, best_replace = copy(edited), true
    local changed = {}
    for _, cid in ipairs(keys(retail)) do
        if (edited[cid] or 0) ~= (retail[cid] or 0) then changed[cid] = edited[cid] or 0 end
    end
    for _, cid in ipairs(keys(edited)) do
        if retail[cid] == nil then changed[cid] = edited[cid] end
    end
    if Pools.same(Pools.apply(retail, changed, false, deck), edited) and count(changed) < count(best) then
        best, best_replace = changed, false
    end
    -- Often less is needed: a card taken out or put in, the rest scaled as the port scales them. Start from
    -- those, and list whatever still differs.
    local listed = {}
    for cid, weight in pairs(changed) do
        if weight == 0 or (retail[cid] or 0) == 0 then listed[cid] = weight end
    end
    -- The cards left alone were all scaled by one ratio, their share rounded down or up: the ratio most cards agree
    -- on is that one, and the cards it does not explain are the changed ones.
    local ends = {}
    for cid, weight in pairs(retail) do
        if edited[cid] and weight ~= 0 then
            ends[#ends + 1] = {at = (edited[cid] - 1) / weight, step = 1}
            ends[#ends + 1] = {at = (edited[cid] + 1) / weight, step = -1}
        end
    end
    table.sort(ends, function(a, b)
        if a.at ~= b.at then return a.at < b.at end
        return a.step < b.step
    end)
    local open, most, ratio = 0, 0, nil
    for i, each in ipairs(ends) do
        open = open + each.step
        if open > most then most, ratio = open, (each.at + ends[i + 1].at) / 2 end
    end
    for cid in pairs(changed) do
        if ratio and edited[cid] and (retail[cid] or 0) ~= 0 and math.abs(edited[cid] - retail[cid] * ratio) >= 1 then
            listed[cid] = edited[cid]
        end
    end
    if next(listed) == nil then
        -- Scaling alone would do, but an edit that lists no card is none to the game (tables.c read_pool): one is listed.
        local first
        for cid in pairs(edited) do if not first or cid < first then first = cid end end
        if first then listed[first] = edited[first] end
    end
    for _ = 1, 8 do
        if count(listed) >= count(best) then break end
        local result = Pools.apply(retail, listed, false, deck)
        if Pools.same(result, edited) then
            best, best_replace = copy(listed), false
            break
        end
        result = result or {}
        for _, cid in ipairs(keys(result)) do
            if (edited[cid] or 0) ~= result[cid] then listed[cid] = edited[cid] or 0 end
        end
        for _, cid in ipairs(keys(edited)) do
            if (result[cid] or 0) ~= edited[cid] then listed[cid] = edited[cid] end
        end
    end
    -- A card the scaling brings out right by itself is not the author's: the edit goes without it. Every key typed in
    -- the weight field comes here, so only for a short edit.
    if not best_replace and count(best) <= 64 then
        local ids = keys(best)
        table.sort(ids)
        for _, cid in ipairs(ids) do
            if count(best) == 1 then break end    -- an edit that lists no card is none to the game
            local fewer = copy(best)
            fewer[cid] = nil
            if Pools.same(Pools.apply(retail, fewer, false, deck), edited) then best = fewer end
        end
    end
    return best, best_replace
end

return Pools
