-- LANGUAGE applies in place: SYSTEM's first row stepped to the next language and APPLY (Start) load it without a restart
-- (the wait screen for a pass, then the language's content, translations and art; .claude/docs/engine/LANGUAGES.md "Changing the
-- language"); the menus go on and a practice plays in it. The log says "language <letter>: loaded".
--   bust_a_groove --disc <disc> --auto scripts/auto/language_switch.lua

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
expect(to_row(4), "the cursor reaches OPTION")
press("start") wait(10)
expect(to_row(5), "the cursor reaches SYSTEM")
press("start") wait(10)
expect(state().screen == "options", "SYSTEM opens the settings")
press("right") wait(5)
press("start") wait(30)   -- APPLY: the wait screen, then the load
expect(state().screen == "options", "the settings stay open after the load")
press("circle") wait(10)
press("circle") wait(10)
local m = state().menu
expect(state().screen == "menu" and m and m.name == "main", "back on the main menu")
expect(to_row(3), "the cursor reaches PRACTICE")
press("start")
expect(wait_until(screen_is("select"), 900), "the dancer select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the practice plays in the new language")
wait(100)
log("language_switch: done")
quit()
