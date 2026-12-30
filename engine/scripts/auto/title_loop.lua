-- The title left alone: it idles into its demo, the demo plays to its own end, the logos and the opening movie follow,
-- and the title comes back. Under the logos and the movie no round is held (the demo's went before them), and the
-- movie's pictures make no texture slots (a movie makes and frees a texture a picture: a freed slot is taken again).
-- Each logo is skipped after 60 of its steps and the movie after 120.
--   bust_a_groove --disc <disc> --auto scripts/auto/title_loop.lua   (tests/test_title_loop.c: uncapped, no vsync)
local function screen_is(name) return function(s) return s.screen == name end end

-- the start's own logos and movie are skipped
expect(wait_until(function(s)
	if s.screen == "logos" or s.screen == "movie" then
		press("start")
	end
	return s.screen == "title"
end, 4000000), "the title (" .. state().screen .. ")")
expect(not state().held.round, "the title holds no round")
console("speed max")   -- a game frame a loop: the title's wait and the demo are counted in game frames
expect(wait_until(screen_is("battle"), 4000000), "the title idles into the demo (" .. state().screen .. ")")
expect(state().held.round, "the demo is a round")
local logos, movie, under, first, last = 0, 0, 0, nil, nil
expect(wait_until(function(s)
	if s.screen == "logos" or s.screen == "movie" then
		under = under + (s.held.round and 1 or 0)
	end
	if s.screen == "logos" then
		logos = logos + 1
		if logos % 60 == 0 then
			press("start")
		end
	elseif s.screen == "movie" then
		movie = movie + 1
		first = first or s.held.textures
		last = s.held.textures
		if movie == 120 then
			press("start")
		end
	end
	return s.screen == "title"
end, 4000000), "the demo ends by itself, and the title is back (" .. state().screen .. ")")
print(string.format("title loop: %d steps of logos, %d of the movie, %d with a round held; %d texture slots at the movie's start, %d at its end",
	logos, movie, under, first or -1, last or -1))
expect(movie >= 120, "the movie played (" .. movie .. " steps)")
expect(under == 0, "no round is held under the logos and the movie (" .. under .. " of " .. (logos + movie) .. " steps)")
expect(first and last <= first + 2, "the movie's pictures make no texture slots (" .. tostring(first) .. " then " .. tostring(last) .. ")")
expect(not state().held.round, "the title holds no round after it")
quit()
