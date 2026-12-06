-- The battle's debug keys: F5 makes player 1 play itself (it scores with no input), F6 steps the stage's tier, F7 the free
-- camera (WASD, Space / C, the mouse or the arrows; read held, not driven here; it also moves in the F9 freeze).
--   bust_a_groove --disc <disc> --auto scripts/auto/debug_keys.lua

local function screen_is(name) return function(s) return s.screen == name end end
local F5, F6, F7 = string.char(128 + 62), string.char(128 + 63), string.char(128 + 64)
expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200) press("start")
expect(wait_until(screen_is("select"), 900), "the select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the battle")
key(F5) wait(2)
key(F6) wait(2)
key(F7) wait(2)
-- (the free camera's keys are read held; the automation only presses keys, so its movement is not driven here)
expect(wait_until(function(s) return s.battle.players[1].score > 0 end, 6000), "player 1 scores by itself")
log("player 1 score " .. state().battle.players[1].score)
quit()
