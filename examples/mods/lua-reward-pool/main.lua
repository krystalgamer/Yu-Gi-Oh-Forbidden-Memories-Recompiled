-- The Reward Pool Selector mod (mods/reward-pool-selector, in C) as a script: a won duel's cards come from the pool the
-- player chose, whatever the rank. 0 leaves it to the rank, as the game does.
yfm.on("drop", function(e)
    local chosen = yfm.setting("pool", 0)
    if chosen > 0 then e.pool = chosen end
end)
