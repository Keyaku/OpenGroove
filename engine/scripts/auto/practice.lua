-- Practice: the stage plays at once under the start level select (no freeze), Right raises the level shown, and the first
-- beat starts the turns with it; Start pauses, its MANUAL opens the manual over the held round (BACK, Esc: the pause again),
-- RETRY begins again.
--   bust_a_groove --disc <disc> --auto scripts/auto/practice.lua

local function screen_is(name) return function(s) return s.screen == name end end
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200)
expect(to_row(3), "the cursor reaches PRACTICE")
press("start")
expect(wait_until(screen_is("select"), 900), "the dancer select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the practice plays")
local t0 = state().battle.tick
wait(20)
expect(state().battle.tick > t0, "the stage runs under the level select")
press("right") wait(2)
expect(wait_until(function(s) return s.battle and s.battle.tick > 1200 end, 2000), "past the first beat")
press("start") wait(40)
expect(state().screen == "pause", "Start pauses")
-- MANUAL, the pause's middle row: the manual over the held round; BACK and Esc close it, back to the pause
press("down") wait(5)
press("cross") wait(10)
expect(state().screen == "manual", "MANUAL opens the manual (" .. state().screen .. ")")
press("right") wait(30)
expect(state().screen == "manual", "the manual turns its page")
press("circle") wait(10)
expect(state().screen == "pause", "BACK: the pause again (" .. state().screen .. ")")
press("cross") wait(10)
expect(state().screen == "manual", "MANUAL again")
key("\27") wait(10)
expect(state().screen == "pause", "Esc: the pause again (" .. state().screen .. ")")
press("up") wait(5)
press("start") wait(5)
expect(state().screen == "battle" and state().battle.tick < 50, "RETRY begins again")
quit()
