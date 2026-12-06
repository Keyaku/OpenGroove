-- Shots of a battle at fixed battle ticks, for comparing two builds or two packs by numbers (tools/dev/ab_compare.py runs it).
--   BUST_AB_DIR=<dir> BUST_AB_TICKS=500,1500,... bust_a_groove --battle --single --autoplay --auto scripts/auto/ab_shots.lua
-- A smooth preset draws between ticks at the wall clock's moment, so a shot is taken inside the debug freeze: F9 a few
-- ticks early, H (the freeze's layer hidden), N (one game frame) up to the tick, the shot, F9 again. Each shot is <dir>/<tick>.png; the log's "ab:" line
-- gives the tick each one stood at (one past its tick does not compare). The run ends after the last shot, or with the round.
-- BUST_AB_SPEED=N|max runs the round at the console's speed between the shots, back at 1 a little before each one (a round is
-- the same at any speed; a build without the console's speed leaves it unset).

local DIR = env("BUST_AB_DIR")
local list = env("BUST_AB_TICKS")
expect(DIR ~= nil and list ~= nil, "BUST_AB_DIR and BUST_AB_TICKS are set")
if not (DIR and list) then return end

local F9 = string.char(128 + 66)
local LEAD = 12   -- ticks before the shot's tick to freeze at
local SLOW = 60   -- ticks before the freeze to be back at speed 1 (a pass at speed 16 runs 16 ticks)
local SPEED = env("BUST_AB_SPEED")
local function speed(v) if SPEED then console("speed " .. v) end end
speed(SPEED)
-- the error line off: it holds a message for a stretch of wall-clock time, which a shot would show or not by the machine's
-- pace (a build without console() keeps it)
if console then console("errors off") end

local ticks = {}
for t in list:gmatch("%d+") do ticks[#ticks + 1] = tonumber(t) end
table.sort(ticks)

local function in_battle(s) return s.battle ~= nil and (s.screen == "battle" or s.screen == "frozen") end
if not wait_until(function(s) return s.screen == "battle" and s.battle ~= nil end, 10000000) then
	expect(false, "the battle starts")
	return
end

local stood = {}
local frozen = false
for i, t in ipairs(ticks) do
	if not frozen then
		if SPEED then
			wait_until(function(s) return not in_battle(s) or s.battle.tick >= t - LEAD - SLOW end, 100000000)
			speed(1)
		end
		local ok = wait_until(function(s) return not in_battle(s) or s.battle.tick >= t - LEAD end, 100000000)
		if not ok or not in_battle(state()) then break end
		key(F9)
		if not wait_until(function(s) return s.screen == "frozen" end, 60) then
			expect(false, "F9 freezes at tick " .. t)
			break
		end
		frozen = true
		if #stood == 0 then key("h") wait(2) end   -- the freeze's layer off (it holds for the run): its loop count is the run's own
	end
	while state().battle and state().battle.tick < t do
		key("n")
		wait(3)
	end
	wait(2)
	shot(string.format("%s/%d.png", DIR, t))
	wait(2)
	stood[#stood + 1] = string.format("%d %d", t, state().battle and state().battle.tick or -1)
	local nxt = ticks[i + 1]
	if not nxt or nxt - LEAD > t then   -- a shot close after this one is stepped to in the freeze
		key(F9)
		wait_until(function(s) return s.screen ~= "frozen" end, 60)
		frozen = false
		speed(SPEED)
	end
end
log("ab: " .. table.concat(stood, ", "))
quit()
