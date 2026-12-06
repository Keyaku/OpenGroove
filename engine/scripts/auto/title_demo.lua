-- The title's demo battle: the title idles into it (0x5db ticks), its round is loaded then and there behind the plain
-- loading page (nothing is loaded for it, or for any round, before the title), it plays, and START brings the title back;
-- the next demo, Enter (the keyboard's CONFIRM, an action and no pad button) does too.
--   bust_a_groove --disc <disc> --auto scripts/auto/title_demo.lua
local function screen_is(name) return function(s) return s.screen == name end end

expect(wait_until(screen_is("title"), 3000), "the title")
expect(wait_until(function(s) return s.screen == "loading" or s.screen == "battle" end, 4000), "the title idles into the demo's load")
expect(wait_until(screen_is("battle"), 3000), "the demo's round loads (" .. state().screen .. ")")
local t0 = state().battle.tick
expect(wait_until(function(s) return s.battle and s.battle.tick > t0 + 100 end, 1500), "the demo plays (tick " .. tostring(state().battle.tick) .. ")")
press("start")
expect(wait_until(screen_is("title"), 1500), "START ends the demo (" .. state().screen .. ")")
expect(wait_until(screen_is("battle"), 8000), "the title idles into the demo again (" .. state().screen .. ")")
local t1 = state().battle.tick
expect(wait_until(function(s) return s.battle and s.battle.tick > t1 + 100 end, 1500), "the second demo plays")
key("\r")
expect(wait_until(screen_is("title"), 300), "Enter ends the demo (" .. state().screen .. ")")
quit()
