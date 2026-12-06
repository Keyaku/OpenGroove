-- The SOUND page and the calibration of a Bluetooth output's delay, by keys (BUST_BLUETOOTH=1 gives a desktop run the section):
--   BUST_BLUETOOTH=1 bust_a_groove --disc <disc> --auto scripts/auto/sound_page.lua
expect(wait_until(function(s) return s.screen == "title" end, 3000), "the title")
wait(120)
press("start")
expect(wait_until(function(s) return s.screen == "menu" and s.menu and s.menu.name == "main" end, 900), "the main menu")
wait(200)
local function to(n) for _ = 1, n do press("down") wait(6) end end
local function menu_is(name) return function(s) return s.screen == "menu" and s.menu and s.menu.name == name end end
for _ = 1, 8 do
	if state().menu.cursor == 4 then break end
	press("down") wait(6)
end
press("cross")
expect(wait_until(menu_is("options"), 600), "OPTIONS")
wait(20)
press("cross")
expect(wait_until(function(s) return s.screen == "page" end, 300), "SOUND opens the port's page")
wait(20)
shot("sound_page.png") wait(3)
to(3)   -- SONG, OUTPUT, MUSIC VOLUME, MUSIC TEST
press("cross") wait(60)
press("triangle") wait(10)
expect(state().screen == "page", "Triangle stops the test track and the page stays")
to(5)   -- SE VOLUME, SE TEST, RESET SOUND, SOUND DELAY, CALIBRATE
press("cross") wait(60)
shot("calibrate.png") wait(3)
press("right") wait(4) press("right") wait(4)
press("down") wait(4) press("cross") wait(20)
expect(state().screen == "page", "APPLY returns to the page")
press("circle")
expect(wait_until(menu_is("options"), 300), "BACK returns to OPTIONS")
log("sound_page: done")
quit()
