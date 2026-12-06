-- A versus round's prompts through the real game loop (.claude/docs/engine/MENUS.md "Esc and the prompts"): player 2's Start pauses and the
-- pause is player 2's alone; the round's end asks REMATCH / EXIT, the winner's to answer; REMATCH plays again, EXIT is the
-- versus select. The script's keys are player 2's (T confirm, Y Start, S down).
--   bust_a_groove --disc <disc> --auto scripts/auto/versus_prompts.lua

local ENTER = string.char(13)
local function cmd(line) key("`") wait(3) type(line) wait(1) key(ENTER) wait(2) key("`") wait(3) end
local function scr(n) return function(s) return s.screen == n end end
expect(wait_until(scr("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(scr("menu"), 600), "the menu")
wait(200)
for _ = 1, 12 do if state().menu.cursor == 2 then break end press("down") wait(12) end
press("cross")
expect(wait_until(function(s) return s.versus ~= nil end, 900), "the versus select")
wait(300)
for _ = 1, 20 do if state().versus.phase == 1 then break end press("cross") wait(15) end
expect(state().versus.phase == 1, "player 1 locks and picks the stage")
key("t") wait(20)
for _ = 1, 20 do if state().versus == nil or state().versus.phase == 2 then break end press("cross") wait(15) end
expect(wait_until(scr("battle"), 6000), "the versus round")
expect(wait_until(function(s) return s.battle.tick > 400 end, 6000), "it plays")
-- player 2's pause is player 2's
key("y") wait(5)
expect(state().screen == "pause", "P2's Start pauses (" .. state().screen .. ")")
wait(40) press("down") wait(5) press("cross") wait(10)
expect(state().screen == "pause", "P1 cannot answer P2's pause")
key("t") wait(30)
expect(wait_until(function(s) return s.screen == "battle" and s.battle.tick < 300 end, 3000), "P2's RETRY restarts the round")
expect(wait_until(function(s) return s.battle.tick > 400 end, 6000), "it plays again")
cmd("end lose")
expect(wait_until(scr("versus_prompt"), 4000), "P2 won: the end prompt (" .. state().screen .. ")")
wait(20) press("cross") wait(10) press("start") wait(10)
expect(state().screen == "versus_prompt", "P1 cannot answer the winner's prompt")
key("t")
expect(wait_until(function(s) return s.screen == "battle" and s.battle.tick < 300 end, 3000), "P2's REMATCH restarts the round")
expect(wait_until(function(s) return s.battle.tick > 400 end, 6000), "the rematch plays")
cmd("end win")
expect(wait_until(scr("versus_prompt"), 4000), "P1 won: the end prompt")
wait(20) key("s") wait(5) key("t") wait(10)
expect(state().screen == "versus_prompt", "P2 cannot answer P1's prompt")
press("down") wait(5) press("cross")
expect(wait_until(function(s) return s.versus ~= nil end, 2000), "P1's EXIT: the versus select (" .. state().screen .. ")")
quit()
