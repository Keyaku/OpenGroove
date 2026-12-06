-- A slider pressed holds the finger to its lift (.claude/docs/engine/MENUS.md "A slider"): on the SOUND page, MUSIC VOLUME
-- pressed at its left end, the finger dragged far below the row and past the track's right end, then lifted. The volume ends
-- at 100 and the page neither scrolled away nor left: the caller reads music_volume in the run's settings.txt.
--   bust_a_groove --disc <disc> --touch-sim --auto scripts/auto/slider_hold.lua
local function sliders()
	local out = {}
	for _, b in ipairs(state().touch) do if b.name == "slider" then out[#out + 1] = b end end
	return out
end
local function menu_is(name) return function(s) return s.screen == "menu" and s.menu and s.menu.name == name end end

expect(wait_until(function(s) return s.screen == "title" end, 3000), "the title")
wait(120)
press("start")
expect(wait_until(menu_is("main"), 900), "the main menu")
wait(200)
for _ = 1, 8 do
	if state().menu.cursor == 4 then break end
	press("down") wait(6)
end
press("cross")
expect(wait_until(menu_is("options"), 600), "OPTIONS")
wait(20)
press("cross")
expect(wait_until(function(s) return s.screen == "page" end, 300), "the SOUND page")
wait(30)
local s = sliders()
expect(#s >= 1, "the page shows its sliders (" .. #s .. ")")
local t = s[1]   -- MUSIC VOLUME, the first
local y = t.y + t.h // 2
touch(t.x + 2, y) wait(3)
for i = 1, 10 do touch(t.x + 2 + (t.w + 40) * i // 10, y + 9 * i) wait(1) end   -- right past the track, 90 lines down
wait(3)
lift() wait(10)
expect(state().screen == "page", "the page stays")
quit()
