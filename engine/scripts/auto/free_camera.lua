-- The free camera (F7) owns the camera: while it is on and no key moves it, the eye stays where it is though the battle and
-- its director run; off again, the director moves the camera at once (TESTING.md "Debugging a running build").
--   bust_a_groove --disc <disc> --battle --auto scripts/auto/free_camera.lua

local F7 = string.char(128 + 64)
expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.tick > 1500 end, 8000), "battle")
local function moved(loops)
	local first = state().camera.eye local n = 0
	for _ = 1, loops do wait(1) local e = state().camera.eye if e[1] ~= first[1] or e[2] ~= first[2] or e[3] ~= first[3] then n = n + 1 end end
	return n
end
local before = moved(200)
key(F7) wait(3)
local t0 = state().battle.tick
local during = moved(400)
local t1 = state().battle.tick
key(F7) wait(3)
local after = moved(200)
log(string.format("camera moved: before %d/200, free cam %d/400 (ticks %d), after %d/200", before, during, t1 - t0, after))
expect(before > 50 and during == 0 and t1 - t0 > 100 and after > 50, "the free camera owns the camera; the director runs and takes it back")
quit()
