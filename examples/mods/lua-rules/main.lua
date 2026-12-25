-- The rules of examples/mods/gameplay-rules (rules.c), as a script: the same file runs on every platform.

yfm.on("damage", function(e)
    local percent = math.max(0, math.min(yfm.setting("damage_percent", 100), 300))
    e.amount = e.amount * percent // 100
end)

yfm.on("fusion", function(e)
    if yfm.setting("fusion", 0) == 0 then return end
    -- Blue-eyes White Dragon and Mystical Elf, in either order, make Hitotsu-me Giant.
    if e.first == 1 and e.second == 2 or e.first == 2 and e.second == 1 then return 3 end
end)
