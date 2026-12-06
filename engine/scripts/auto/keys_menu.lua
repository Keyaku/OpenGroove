-- Keys as actions on the front end: Esc (ESCAPE) asks REALLY QUIT? on every menu, a list opened in place included, and
-- answers NO on it; Backspace (BACK) answers NO, goes back in a list, and asks on the title and the top menu; Enter
-- (CONFIRM) leaves the title; Z (the Circle move) does not go back.
--   bust_a_groove --disc <disc> --auto scripts/auto/keys_menu.lua

local function screen_is(name) return function(s) return s.screen == name end end
local ESC, ENTER, BS = string.char(27), string.char(13), string.char(8)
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
key(ESC)
expect(wait_until(screen_is("quit"), 10), "Esc on the title asks")
wait(5) key(BS)
expect(wait_until(screen_is("title"), 10), "Backspace (BACK) is NO")
wait(5) key(ENTER)
expect(wait_until(screen_is("menu"), 600), "Enter (CONFIRM) leaves the title")
wait(200)
key(ESC) wait(3)
expect(state().screen == "quit", "Esc on the top menu asks")
key(ESC) wait(3)
expect(state().screen == "menu", "Esc on REALLY QUIT? is NO")
key(BS) wait(3)
expect(state().screen == "quit", "Backspace on the top menu asks")
key(BS) wait(3)
expect(state().screen == "menu", "and Backspace is NO")
key("z") wait(3)
expect(state().screen == "menu", "Z (the Circle move) does not go back")
expect(to_row(4), "the cursor reaches OPTION")
key(ENTER) wait(10)
expect(state().menu and state().menu.name == "options", "the options list")
key(ESC) wait(3)
expect(state().screen == "quit", "Esc in a list asks too")
key(ESC) wait(3)
expect(state().screen == "menu" and state().menu.name == "options", "NO: the list again")
key(BS) wait(10)
expect(state().menu and state().menu.name == "main", "Backspace goes back to the main menu")
log("ok")
quit()
