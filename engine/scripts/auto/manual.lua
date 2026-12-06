-- The in-game manual through the real game loop (.claude/docs/engine/MENUS.md "The manual"): EXTRA > MANUAL opens the
-- booklet over the list, Right and Left turn its pages (the picture changes), the shoulders change section, BACK returns to
-- the EXTRA list.
--   bust_a_groove --disc <disc> --auto scripts/auto/manual.lua

local function screen_is(name) return function(s) return s.screen == name end end
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end
local shots = nil   -- a directory to write each page into, for a look

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200)
-- EXTRA is the main menu's last row (Up from the first wraps to it); MANUAL is its first
expect(to_row(1), "the first row")
press("up") wait(15)
expect(state().menu.cursor > 3, "Up wraps to the last row (" .. state().menu.cursor .. ")")
press("cross")
expect(wait_until(function(s) return s.menu and s.menu.name == "extra" end, 300), "the EXTRA list (" .. tostring(state().menu and state().menu.name) .. ")")
wait(30)
expect(state().menu.cursor == 1, "MANUAL is EXTRA's first row")
press("cross")
expect(wait_until(screen_is("manual"), 200), "the manual opens (" .. state().screen .. ")")
wait(30)
local n = 0
local function page(name)
	n = n + 1
	if shots then shot(shots .. "/manual_" .. string.format("%02d", n) .. "_" .. name .. ".png") wait(3) end
end
page("first")
for i = 1, 3 do press("right") wait(30) page("right" .. i) end
press("r1") wait(30) page("r1")
press("r1") wait(30) page("battle")
for i = 1, 7 do press("right") wait(30) page("battle" .. i) end
press("r1") wait(30) press("r1") wait(30) page("dancers")
press("right") wait(30) page("dancers2")
expect(state().screen == "manual", "still the manual")
press("circle")
expect(wait_until(function(s) return s.screen == "menu" and s.menu and s.menu.name == "extra" end, 200), "BACK: the EXTRA list again (" .. state().screen .. ")")
quit()
