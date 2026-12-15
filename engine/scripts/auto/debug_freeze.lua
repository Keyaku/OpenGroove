-- The debug freeze: F9 freezes the battle, N steps one game frame and freezes again, H hides the layer (the picture stays the
-- frame's own), F9 resumes. A stepped frame is drawn on its tick, whatever the graphics type (a smooth one draws a played
-- round between ticks, at the wall clock's moment: a stepped picture drawn so would differ from run to run).
--   bust_a_groove --disc <disc> --auto scripts/auto/debug_freeze.lua   (tests/test_debug_freeze.c runs it)

local function screen_is(name) return function(s) return s.screen == name end end
local F9 = string.char(128 + 66)
expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200) press("start")
expect(wait_until(screen_is("select"), 900), "the select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the battle")
wait(300)
key(F9) wait(3)
expect(state().screen == "frozen", "F9 freezes")
local t0 = state().battle.tick
wait(20)
expect(state().battle.tick == t0, "nothing moves while frozen")
key("n") wait(4)
local t1 = state().battle.tick
log("step: tick " .. t0 .. " -> " .. t1)
expect(state().screen == "frozen" and t1 > t0 and t1 - t0 <= 2, "N steps one game frame and freezes again")
for i = 1, 6 do
	expect(state().battle.sub == 0, "step " .. i .. " is drawn on its tick (drawn at " .. state().battle.sub .. " of a tick past it)")
	key("n") wait(4)
end
expect(state().battle.tick == t1 + 6, "six more steps, six game frames (" .. state().battle.tick - t1 .. ")")
key("h") wait(2)
key("h") wait(2)
key(F9) wait(5)
expect(state().screen == "battle" and state().battle.tick > t1, "F9 resumes")
log("debug freeze: done")
quit()
