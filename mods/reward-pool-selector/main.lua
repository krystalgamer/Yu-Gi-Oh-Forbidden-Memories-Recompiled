-- The Reward Pool Selector mod (mod.json beside this file; notes/card-drops.md, "Mods"): each card of a won duel comes from the
-- opponent's pool that the player chose, whatever the rank. The rank, and the starchips it gives, stay the duel's own.
yfm.on("drop", function(e)
    local chosen = yfm.setting("pool", 0) -- 0 leaves it to the rank, as the game does; a settings file may say anything
    if chosen >= 1 and chosen <= 3 then e.pool = chosen end -- S/A-POW, B/C/D, S/A-TEC
end)
