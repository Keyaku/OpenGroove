-- The help box's toggle over a round's prompts: Tab (SELECT's key) and the pad's SELECT switch it on the pause and on Free
-- Play's end prompt, where the prompt draws its help button (.claude/docs/engine/MENUS.md "The help").
--   bust_a_groove --disc <disc> --battle --single --auto scripts/auto/help_prompts.lua   (debug tools on: the console's `end`)

local TAB = string.char(9)
local function toggles(how, what)
	local before = state().help
	if how == "tab" then key(TAB) else press("select") end
	wait(10)
	expect(state().help ~= before, what .. ": " .. how .. " toggles the help")
end

expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.beat >= 2 end, 6000), "the battle")
key("p") wait(10)
expect(state().screen == "pause", "paused")
toggles("tab", "the pause")
toggles("select", "the pause")
wait(60) key("p") wait(60)
expect(state().screen == "battle", "P on the pause: RETRY, back in a round")
console("end win")
expect(wait_until(function(s) return s.screen == "free_prompt" end, 3000), "Free Play's end prompt")
wait(30)
toggles("tab", "the end prompt")
toggles("select", "the end prompt")
expect(state().screen == "free_prompt", "the prompt stays up")
log("ok")
quit()
