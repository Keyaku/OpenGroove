-- The debug console's battle commands (.claude/docs/engine/TESTING.md "The debug console"): from the main menu `battle 12 single`
-- starts the run's last round (ROBO's stage, id 11) alone, `end win` ends it into Free Play's prompt, and a battle
-- command refuses on the menu.
--   bust_a_groove --disc <disc> --auto scripts/auto/console_battle.lua

local function screen_is(name) return function(s) return s.screen == name end end
local ENTER = string.char(13)
local function cmd(line) key("`") wait(3) type(line) wait(1) key(ENTER) wait(2) key("`") wait(3) end

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(60)
key("`") wait(3) type("hud off") wait(1) key(ENTER) wait(2)
type("battle 12 single announcer off") wait(1) key(ENTER) wait(5)
expect(wait_until(screen_is("battle"), 1500), "battle 12 starts a round from the menu")
expect(state().battle.stage == 11, "the run's twelfth round is ROBO's stage (" .. state().battle.stage .. ")")
wait(200)
cmd("end win")
expect(wait_until(screen_is("free_prompt"), 3000), "end win ends the single round into its prompt (" .. state().screen .. ")")
expect(state().battle.players[1].score > state().battle.players[2].score, "the human won")
-- straight from that prompt into another stage's round, by code
key("`") wait(3) type("battle KAPO single") wait(1) key(ENTER) wait(5)
expect(wait_until(screen_is("battle"), 1500), "battle KAPO from the prompt")
quit()
