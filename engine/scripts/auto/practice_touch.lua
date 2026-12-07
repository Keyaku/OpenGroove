-- Practice on a touch screen: the level select's buttons (the d-pad's LEFT / RIGHT, the confirm face, PAUSE; no bar), the pause's bar (CONFIRM, no BACK: the pause takes none), its MANUAL through the bar's
-- CONFIRM, and the manual's BACK on the bar, back to the pause; the result's bar (CONFIRM, no BACK: RETRY / QUIT take none).
--   bust_a_groove --disc <disc> --touch-sim --auto scripts/auto/practice_touch.lua

local function screen_is(name) return function(s) return s.screen == name end end
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200)
expect(to_row(3), "the cursor reaches PRACTICE")
press("start")
expect(wait_until(screen_is("select"), 900), "the dancer select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the practice plays")
local t0 = state().battle.tick
wait(20)
expect(state().battle.tick > t0, "the stage runs under the level select")
local function button(name)
	for _, b in ipairs(state().touch) do if b.name == name then return b end end
end
local function count(name)
	local n = 0
	for _, b in ipairs(state().touch) do if b.name == name then n = n + 1 end end
	return n
end
local function tap_at(b, dx) touch(b.x + b.w // 2 + dx, b.y + b.h // 2) wait(2) lift() wait(10) end
local function tap(b) tap_at(b, 0) end
local function lv() local p = state().battle.players return p[1].level * 10 + p[2].level end
touch(10, 10) wait(2) lift() wait(10)   -- the first touch shows the buttons
expect(button("dpad") ~= nil and count("confirm") == 1 and button("pause") ~= nil, "the level select: d-pad, confirm, PAUSE")
expect(button("back") == nil and button("triangle") == nil and button("square") == nil, "the level select: no bar, no other face")
local d = button("dpad")
if d then
	local l0 = lv()
	tap_at(d, d.w // 3)
	expect(lv() > l0, "the d-pad's right: a level up")
	tap_at(d, -(d.w // 3))
	expect(lv() == l0, "the d-pad's left: back down")
	tap_at(d, d.w // 3)
end
if button("confirm") then tap(button("confirm")) end
expect(wait_until(function(s) return s.battle and s.battle.tick > 1200 end, 2000), "past the first beat")
expect(button("triangle") ~= nil, "confirmed: the battle's buttons")
local p = button("pause")
expect(p ~= nil, "PAUSE listed")
if p then tap(p) end
expect(wait_until(function(s) return s.screen == "pause" end, 30), "the pause")
wait(40)
expect(button("confirm") ~= nil and button("back") == nil, "the pause's bar: CONFIRM, no BACK")
press("down") wait(5)
tap(button("confirm"))
expect(state().screen == "manual", "the bar's CONFIRM on MANUAL opens the manual (" .. state().screen .. ")")
expect(button("back") ~= nil, "the manual's bar has BACK")
if button("back") then tap(button("back")) end
expect(state().screen == "pause", "BACK: the pause again (" .. state().screen .. ")")
press("up") wait(5)   -- MANUAL to RETRY
tap(button("confirm"))
expect(wait_until(function(s) return s.screen == "battle" end, 200), "RETRY: the round again")
wait(20)
if button("confirm") then tap(button("confirm")) end
console("speed max")
expect(wait_until(screen_is("practice_result"), 60000), "the result (" .. state().screen .. ")")
console("speed 1")
wait(40)
expect(button("confirm") ~= nil and button("back") == nil, "the result's bar: CONFIRM, no BACK")
log("practice_touch: done")
quit()
