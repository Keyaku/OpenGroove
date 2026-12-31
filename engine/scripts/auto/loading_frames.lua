-- The loading page's every frame: Free Play from the menus, then a round straight after that one; a shot of each pass until
-- the round is up, and the numbers of the shots that are the page's (a "loading frames:" line a page). The page stands
-- still, so they are one picture; tests/test_loading_frames.c compares them.
--   BUST_AUTO_DIR=<dir> bust_a_groove --disc <disc> --auto scripts/auto/loading_frames.lua
local DIR = env("BUST_AUTO_DIR")
expect(DIR ~= nil, "BUST_AUTO_DIR is set")
if not DIR then return end
local function screen_is(name) return function(s) return s.screen == name end end

expect(wait_until(screen_is("title"), 4000000), "the title (" .. state().screen .. ")")
console("speed max")   -- the menus' waits in game frames, not in seconds
wait(80)
press("start")
expect(wait_until(screen_is("menu"), 4000000), "the menu (" .. state().screen .. ")")
wait(200)
press("start")
expect(wait_until(screen_is("select"), 4000000), "the dancer select (" .. state().screen .. ")")
wait(200)
press("r1")
wait(2)
press("start")                          -- the own dancer
wait(10)
press("down")
wait(2)
console("speed 1")
wait(60)
local n = 0
-- `go` begins a round's load. A shot asked for in one pass is of the next one's frame: the page's first is the one asked for
-- before the page was up.
local function page(go)
	local first, last = nil, nil
	go()
	for _ = 1, 100000 do
		local s = state().screen
		if s == "loading" then
			first = first or n
			last = n + 1
		elseif first then
			break
		end
		n = n + 1
		shot(string.format("%s/page-%05d.png", DIR, n))
		wait(1)
	end
	expect(state().screen == "battle", "the round (" .. state().screen .. ")")
	expect(first and last > first + 20, "the page was up for more than twenty frames")
	print(string.format("loading frames: %d to %d", first or 0, last or -1))
end
page(function() press("start") end)     -- the opponent
wait(60)
page(function() console("battle 3 p1 HIRO announcer on") end)
print("loading frames: done")
quit()
