-- A tour of the screens that asserts nothing about the data: the title, the main menu, the 1P select into a Story round
-- (paused and quit), the versus select, a practice round, the options list and its pages. With game data missing a step
-- lands where the fallback sends it (a round that cannot load: the menu, with a notice); what the tour checks is that every
-- step ends on a screen and the engine keeps running (.claude/docs/engine/CONTENT.md "Fallbacks").
--   bust_a_groove --disc <disc> --auto scripts/auto/tour.lua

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
	for _ = 1, 6 do
		if state().screen == "menu" and state().menu and state().menu.name == "main" then return true end
		key(BS) wait(30)
		if state().screen == "quit" then key(BS) wait(10) end
	end
	return state().screen == "menu"
end
local function quit_round(what)
	-- pause, then the dialog's last row (QUIT)
	wait(300)
	log(what .. ": in the round at tick " .. tostring(state().battle and state().battle.tick))
	press("start") wait(40)
	if state().screen ~= "pause" then log(what .. ": no pause (" .. state().screen .. ")") return end
	press("down") wait(5) press("down") wait(5) press("start")
	wait_until(on("menu", "select", "versus", "title"), 600)
	log(what .. ": after the pause's last row: " .. state().screen)
end
local function round_from_select(what)
	if not wait_until(on("select"), 900) then log(what .. ": no select (" .. state().screen .. ")") return end
	wait(200) press("start")
	if wait_until(on("battle", "menu", "title"), 2500) and state().screen == "battle" then quit_round(what)
	else log(what .. ": the round did not start: " .. state().screen) end
end

expect(wait_until(on("title"), 4000), "the title")
wait(80) press("start")
expect(wait_until(on("menu"), 900), "the menu")
wait(200)

expect(to_row(1), "row 1")
press("start")
round_from_select("story")
expect(to_menu(), "back on the main menu after the story round")
wait(60)

if to_row(2) then
	press("start")
	if wait_until(on("versus"), 600) then
		wait(250)
		hold("select") wait(2) press("start") wait(2) release("select")
		wait_until(on("menu"), 600)
		log("versus: opened and left: " .. state().screen)
	else log("versus: not opened (" .. state().screen .. ")") end
end
expect(to_menu(), "back on the main menu after the versus select")
wait(60)

expect(to_row(3), "row 3")
press("start")
round_from_select("practice")
expect(to_menu(), "back on the main menu after the practice")
wait(60)

expect(to_row(4), "row 4")
press("start") wait(30)
local m = state().menu
log("options: list " .. tostring(m and m.name))
for row = 1, 6 do
	if state().menu and state().menu.name == "options" and to_row(row) then
		key(ENTER) wait(60)
		log("options row " .. row .. ": " .. state().screen .. " / " .. tostring(state().menu and state().menu.name))
		wait(60)
		key(BS) wait(40)
		if state().screen == "quit" then key(BS) wait(10) end
	end
end
expect(to_menu(), "back on the main menu after the options")
log("ok")
quit()
