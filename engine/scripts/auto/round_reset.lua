-- The debug R and the pause's RETRY restart the round and reload its stage (behaviours, lights, tier, colour start over).
--   bust_a_groove --disc <disc> --auto scripts/auto/round_reset.lua

local function screen_is(name) return function(s) return s.screen == name end end
expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200) press("start")
expect(wait_until(screen_is("select"), 900), "the select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the battle")
wait(600)
local t0 = state().battle.tick
key("r")
wait(2)
local t1 = state().battle.tick
log("reset: tick " .. t0 .. " -> " .. t1)
expect(t1 < t0, "the reset goes back")
wait(300)
press("start") wait(40) press("start")
wait(5)
log("retry: tick " .. state().battle.tick .. " screen " .. state().screen)
wait(200)
expect(state().screen == "battle", "still a battle")
quit()
