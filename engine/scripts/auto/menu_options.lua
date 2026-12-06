-- The main menu's OPTION row opens the options list in place; SYSTEM opens the settings and Circle closes them back to
-- the list; SOUND opens the original option page and GAME the port's page, both returning to the list; SAVES opens the save slots; BACK (Circle, the bottom bar's button: no BACK row) returns to the main menu with its cursor on OPTION (.claude/docs/engine/MENUS.md "The list component").
--   bust_a_groove --disc <disc> --auto scripts/auto/menu_options.lua

local function screen_is(name) return function(s) return s.screen == name end end

-- Down until the cursor is on row `n` of the list shown (1-based); false when it never gets there.
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80)
press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200)
expect(to_row(4), "the cursor reaches OPTION")
press("start") wait(10)
local m = state().menu
expect(state().screen == "menu" and m and m.name == "options" and m.cursor == 1, "the options list opens in place on SOUND")
press("start") wait(10)
expect(state().screen == "page", "SOUND opens its page (the port's, menus/sound.bdat)")
press("circle") wait(10)
m = state().menu
expect(state().screen == "menu" and m and m.name == "options" and m.cursor == 1, "leaving the page returns to the list")
expect(to_row(2), "the cursor reaches GAME")
press("start") wait(10)
expect(state().screen == "page", "GAME opens its page (the port's, menus/game.bdat)")
press("circle") wait(10)
expect(state().screen == "menu", "and back")
expect(to_row(5), "the cursor reaches SYSTEM")
press("start") wait(10)
expect(state().screen == "options", "SYSTEM opens the settings")
press("circle") wait(10)
m = state().menu
expect(state().screen == "menu" and m and m.name == "options" and m.cursor == 5, "Circle closes them back to the list, on SYSTEM")
expect(to_row(3), "the cursor reaches SAVES")
press("start") wait(10)
expect(state().screen == "saves", "SAVES opens the save slots")
press("circle") wait(10)
expect(state().screen == "menu", "Circle closes them")
press("circle") wait(10)
m = state().menu
expect(state().screen == "menu" and m and m.name == "main" and m.cursor == 4, "BACK (the bottom bar's button) returns to the main menu on OPTION")
log("menu_options: done")
quit()
