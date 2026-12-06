-- The front end without a round (.claude/docs/engine/LAYOUT.md "Checks"): the title, the main menu, the 1P select browsed, the
-- versus select's cursors moved, the practice and Dance View selects, every option list and page with its rows walked. No
-- round starts, so a capture run (--shot F --shot-frame N, one game frame a loop) draws the same frames every time: two
-- builds' shots (shot() every N frames, a wrapper the caller adds) compare byte for byte.
--   bust_a_groove --disc <disc> --auto scripts/auto/layout_tour.lua --shot end.png --shot-frame 200000

local ENTER, BS = string.char(13), string.char(8)
local function on(...)
	local names = { ... }
	return function(s) for _, n in ipairs(names) do if s.screen == n then return true end end return false end
end
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end
local function to_menu()
	for _ = 1, 8 do
		if state().screen == "menu" and state().menu and state().menu.name == "main" then return true end
		key(BS) wait(30)
		if state().screen == "quit" then key(BS) wait(10) end
	end
	return state().screen == "menu"
end
local function walk(dir, n, gap)
	for _ = 1, n do press(dir) wait(gap or 12) end
end

expect(wait_until(on("title"), 4000), "the title")
wait(120) press("start")
expect(wait_until(on("menu"), 900), "the menu")
wait(200)
walk("down", 5) walk("up", 5)

-- the 1P select: its intro, the list walked down and up, the mode switched and back
expect(to_row(1), "row 1")
press("start")
if wait_until(on("select"), 900) then
	wait(260)
	walk("down", 12) walk("up", 6)
	press("l1") wait(30) press("l1") wait(30)
	key(BS) wait(60)
else log("1P select: not opened (" .. state().screen .. ")") end
expect(to_menu(), "back on the main menu after the 1P select")
wait(60)

-- the versus select: the cursors moved, then left
if to_row(2) then
	press("start")
	if wait_until(on("versus"), 600) then
		wait(250)
		walk("right", 4) walk("down", 1) walk("left", 2)
		hold("select") wait(2) press("start") wait(2) release("select")
		wait_until(on("menu"), 600)
	else log("versus: not opened (" .. state().screen .. ")") end
end
expect(to_menu(), "back on the main menu after the versus select")
wait(60)

-- the practice and Dance View selects
for _, row in ipairs({ 3, 5 }) do
	if to_row(row) then
		press("start")
		if wait_until(on("select"), 900) then wait(200) walk("down", 3) key(BS) wait(60)
		else log("row " .. row .. ": no select (" .. state().screen .. ")") end
	end
	expect(to_menu(), "back on the main menu after row " .. row)
	wait(60)
end

-- the options: each list and page, its rows walked
expect(to_row(4), "row 4")
press("start") wait(40)
for row = 1, 8 do
	if state().menu and state().menu.name == "options" and to_row(row) then
		key(ENTER) wait(60)
		log("options row " .. row .. ": " .. state().screen .. " / " .. tostring(state().menu and state().menu.name))
		walk("down", 8, 10) walk("up", 3, 10)
		wait(30)
		key(BS) wait(40)
		if state().screen == "quit" then key(BS) wait(10) end
		wait(20)
	end
end
expect(to_menu(), "back on the main menu after the options")
log("ok")
quit()
