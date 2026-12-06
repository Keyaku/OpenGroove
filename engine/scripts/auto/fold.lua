-- A fold's hinge across the screen (.claude/docs/engine/ANDROID.md "Folds and two screens"): the touch controller's buttons all
-- below it, in a battle. Run with the hinge simulated and the fraction of the screen's height its bottom edge is at:
--   BUST_HINGE="across 0.5,20" BUST_FOLD_BELOW=0.51 bust_a_groove --disc <disc> --settings <window W x H> --battle --single --touch-sim --auto scripts/auto/fold.lua
local below = tonumber(env("BUST_FOLD_BELOW"))
expect(below and below > 0 and below < 1, "BUST_FOLD_BELOW names the hinge's bottom edge as a fraction of the height")
wait_until(function() local s = state() return s.battle and s.battle.tick and s.battle.tick > 100 end, 3000)
local t = state().touch
expect(t.screen ~= nil, "the touch buttons' space is the screen's")
local edge = t.screen.y + (below or 0.5) * t.screen.h
local n = 0
for _, b in ipairs(t) do
	n = n + 1
	log(string.format("fold: %s at %d..%d (the hinge's bottom at %.1f)", b.name, b.y, b.y + b.h, edge))
	expect(b.y >= edge - 1, "fold: " .. b.name .. " is below the hinge")
end
expect(n >= 5, "fold: the controller's buttons are listed")
