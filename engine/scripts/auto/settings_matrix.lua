-- One configuration of the settings matrix (tests/settings_matrix.py): from the main menu the SYSTEM rows are set by the
-- console's `system` lines in MATRIX_LINES (";" between them; the graphics type first), then a round is loaded and
-- played. MATRIX_BOOT=1 is the second run, booted with the settings file the first one saved: the rows are not set again.
-- The result is one line, "matrix: menu_ms=M load_ms=L round_ms=R median_ms=D over33=O passes=P ticks=T": the slowest
-- menu pass after the rows were set, the round's load from the command to its first frame (wall clock), its slowest
-- and its median pass in play and how many of its P passes went over 33 ms.

local lines = env("MATRIX_LINES") or ""
local boot = env("MATRIX_BOOT") == "1"
local PLAY_TICKS = boot and 60 or 300

local function screen_is(name) return function(s) return s.screen == name end end

-- the boot: the logos, the intro movie and the title skipped as a player skips them (START until the main menu)
local function to_menu()
	for _ = 1, 400000 do
		if state().screen == "menu" then return true end
		press("start") wait(5)
	end
	return false
end

expect(to_menu(), "the main menu is reached")
wait(10)

local menu_worst = 0
if not boot then
	for line in lines:gmatch("[^;]+") do
		console(line) wait(2)
	end
	for _ = 1, 30 do
		wait(1)
		if state().pass_us > menu_worst then menu_worst = state().pass_us end
	end
end

local t0 = state().micros
console("battle 3 single")
-- the loading page lasts its game frames: far more loops than that when they are not paced
expect(wait_until(screen_is("battle"), 400000), "a round starts (" .. state().screen .. ")")
local load_us = state().micros - t0

local round_worst, ticks, passes = 0, 0, {}
if state().screen == "battle" and state().battle then
	local tick0 = state().battle.tick
	-- the first step in the round reports the loading page's last pass (the round's build): play starts after it
	wait(1)
	for _ = 1, 400000 do
		wait(1)
		local s = state()
		if s.screen ~= "battle" or not s.battle then break end
		if s.pass_us > round_worst then round_worst = s.pass_us end
		passes[#passes + 1] = s.pass_us
		if s.pass_us > 33000 then   -- a slow pass: where in the round
			log(string.format("matrix: slow pass %d of the round, tick %d, %.1f ms", #passes, s.battle.tick, s.pass_us / 1000))
		end
		ticks = s.battle.tick - tick0
		if ticks >= PLAY_TICKS then break end
	end
end
expect(ticks >= PLAY_TICKS, "the round plays " .. PLAY_TICKS .. " ticks (" .. ticks .. ")")
-- the round's typical pass and how many went over two frames at 60 a second: a slow configuration, or one hitch
table.sort(passes)
local median = #passes > 0 and passes[(#passes + 1) // 2] or 0
local over = 0
for _, p in ipairs(passes) do if p > 33000 then over = over + 1 end end
log(string.format("matrix: menu_ms=%.1f load_ms=%.0f round_ms=%.1f median_ms=%.1f over33=%d passes=%d ticks=%d", menu_worst / 1000,
	load_us / 1000, round_worst / 1000, median / 1000, over, #passes, ticks))
quit()
