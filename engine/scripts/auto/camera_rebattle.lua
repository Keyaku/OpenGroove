-- Two ladder battles in a row, the first left through the pause menu's QUIT (to the main menu, MENUS.md "Esc and the prompts"): the second battle's camera must move.
--   bust_a_groove --disc <disc> --auto scripts/auto/camera_rebattle.lua

local function screen_is(name) return function(s) return s.screen == name end end

local function start_ladder(from_menu)
	if not from_menu then
		expect(wait_until(screen_is("title"), 3000), "the title")
		wait(80)
		press("start")
	end
	expect(wait_until(screen_is("menu"), 600), "the menu")
	wait(200)
	press("start")                      -- the first row: the 1P game
	expect(wait_until(screen_is("select"), 900), "the dancer select")
	wait(200)
	press("start")                      -- the dancer under the cursor
	expect(wait_until(screen_is("battle"), 1500), "the battle")
end

local function camera_moves(loops)
	local first = state().camera.eye
	local moved = 0
	for _ = 1, loops do
		wait(1)
		local e = state().camera.eye
		if e[1] ~= first[1] or e[2] ~= first[2] or e[3] ~= first[3] then moved = moved + 1 end
	end
	return moved
end

start_ladder()
local m1 = camera_moves(300)
log("first battle: the camera moved on", m1, "of 300 loops")
expect(m1 > 50, "the first battle's camera moves")

press("start")                          -- the pause menu
expect(wait_until(screen_is("pause"), 100), "the pause menu")
wait(40)
press("down")
wait(2)
press("start")                          -- QUIT
expect(wait_until(screen_is("menu"), 600), "back to the main menu")

start_ladder(true)
local m2 = camera_moves(300)
log("second battle: the camera moved on", m2, "of 300 loops")
expect(m2 > 50, "the second battle's camera moves")
quit()
