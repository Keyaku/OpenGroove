-- A lost Story round through the real game loop (.claude/docs/engine/MENUS.md "Esc and the prompts"). ON LOSS PROMPT (the
-- default): the RETRY / QUIT prompt, RETRY dances the stage again, QUIT shows GAME OVER and goes to the main menu. ON LOSS
-- COUNTDOWN (a settings file with `loss_countdown 1`): the original's count, Esc takes a digit off it as Cross does, Start
-- dances the stage again.
--   bust_a_groove --disc <disc> [--settings DIR/settings.txt] --auto scripts/auto/loss_flow.lua

local function screen_is(name) return function(s) return s.screen == name end end
local ENTER, ESC = string.char(13), string.char(27)
local function cmd(line) key("`") wait(3) type(line) wait(1) key(ENTER) wait(2) key("`") wait(3) end
local function lose()
	expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.tick > 300 and s.battle.phase == 0 end, 3000), "a round in play")
	cmd("end lose")
	expect(wait_until(function(s) return s.battle and (s.battle.cd_state == 1 or s.battle.cd_state == 4) end, 3000), "the loss's screen")
end

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(60)
key("`") wait(3) type("battle 1 announcer off") wait(1) key(ENTER) wait(5)
lose()
if state().battle.cd_state == 4 then
	expect(wait_until(screen_is("loss_prompt"), 200), "the prompt is up (" .. state().screen .. ")")
	key(ESC) wait(20)
	expect(state().screen == "loss_prompt", "Esc opens nothing over it (" .. state().screen .. ")")
	wait(40) press("cross")
	expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.phase == 0 and s.battle.tick < 300 end, 600), "RETRY: the stage again")
	lose()
	expect(wait_until(screen_is("loss_prompt"), 200), "the prompt again")
	wait(40) press("down") wait(5) press("cross")
	expect(wait_until(function(s) return s.battle and s.battle.cd_state == 2 end, 100), "QUIT: GAME OVER")
	expect(wait_until(function(s) return s.screen == "menu" and s.menu and s.menu.name == "main" end, 900), "then the main menu (" .. state().screen .. ")")
else
	expect(state().screen == "battle", "the countdown is the round's own screen (" .. state().screen .. ")")
	wait(20)
	local before = state().battle.cd_step
	key(ESC) wait(10)
	local after = state().battle.cd_step
	expect(state().screen == "battle" and before - after >= 50, "Esc takes a digit off the count, and opens nothing (" .. before .. " -> " .. after .. ", " .. state().screen .. ")")
	press("cross") wait(10)
	expect(after - state().battle.cd_step >= 50, "Cross too")
	press("start")
	expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.phase == 0 and s.battle.tick < 300 end, 600), "Start: the stage again")
end
quit()
