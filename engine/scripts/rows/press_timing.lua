-- PRESS TIMING's value (data/menus/game.bdat): the press window moved earlier by v ticks of 20 ms, 0 the original's.
local M = {}

function M.text(v)
	return v == 0 and "ORIGINAL" or ("-" .. v * 20 .. " MS")
end

return M
