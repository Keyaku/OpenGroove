-- Keys as actions in a battle: Enter (CONFIRM) never pauses, P (PAUSE) pauses, Esc (ESCAPE) pauses in the play; from the
-- song's end the round end prompt freezes the game (the battle's tick stands), Esc again is CONTINUE, QUIT goes to the main
-- menu (.claude/docs/engine/MENUS.md "Esc and the prompts").
--   bust_a_groove --disc <disc> --battle --auto scripts/auto/keys_battle.lua

local function screen_is(name) return function(s) return s.screen == name end end
local ESC, ENTER, BS = string.char(27), string.char(13), string.char(8)
expect(wait_until(screen_is("battle"), 3000), "the battle")
wait(600)
key(ENTER) wait(5)
expect(state().screen == "battle", "Enter does not pause")
key("p") wait(5)
expect(state().screen == "pause", "P pauses")
wait(60) key("p") wait(60)
expect(state().screen == "battle", "P on the pause: RETRY")
key(ESC) wait(5)
expect(state().screen == "pause", "Esc pauses")
wait(60) key("p") wait(60)
expect(state().screen == "battle", "RETRY again")
key(BS) wait(5)
expect(state().screen == "battle", "Backspace (BACK) does not pause")
expect(wait_until(function(s) return s.battle and s.battle.phase ~= 0 end, 80000), "the song ends")
key(ESC) wait(3)
expect(state().screen == "end_prompt", "Esc after the song: the round end prompt")
local t = state().battle.tick
wait(30)
expect(state().battle.tick == t, "the game is frozen under it")
key(ESC) wait(5)
expect(state().screen == "battle", "Esc again: CONTINUE")
wait(10)
expect(state().battle.tick > t, "the game goes on")
if state().battle.phase ~= 3 then
	key(ESC) wait(3)
	expect(state().screen == "end_prompt", "the prompt again")
	press("down") wait(2) press("down") wait(2) press("cross") wait(10)
	expect(wait_until(screen_is("menu"), 600), "QUIT: the main menu")
end
log("ok")
quit()
