-- The touch buttons through the touch simulation (the platform's own event path: a left button event per finger): a
-- battle's face buttons and d-pad (a press, a slide across the arms), PAUSE, and the pause's bar: CONFIRM, which a prompt
-- does not shut out, and no BACK (the original's pause takes none: CONFIRM takes the highlighted row, the first, after its lock).
--   bust_a_groove --disc <disc> --battle --touch-sim --auto scripts/auto/touch_sim.lua
local BIT = { square = 0x01, circle = 0x02, triangle = 0x04, cross = 0x100, up = 0x10, down = 0x20, left = 0x40, right = 0x80 }

local function button(name)
	for _, b in ipairs(state().touch) do if b.name == name then return b end end
end

local function pad() return state().battle and state().battle.pad or -1 end

expect(wait_until(function(s) return s.battle and s.battle.tick > 300 and s.touch.shown end, 3000),
	"a battle with the touch buttons shown")

for _, n in ipairs({ "triangle", "square", "circle", "cross" }) do
	local b = button(n)
	expect(b ~= nil, n .. " is listed")
	if b then
		touch(b.x + b.w // 2, b.y + b.h // 2) wait(3)
		expect(pad() & BIT[n] ~= 0, string.format("%s held at its centre (pad %x)", n, pad()))
		lift() wait(3)
		expect(pad() == 0, string.format("%s let go (pad %x)", n, pad()))
	end
end

local d = button("dpad")
expect(d ~= nil, "the d-pad is listed")
if d then
	local cx, cy = d.x + d.w // 2, d.y + d.h // 2
	local arms = { { "right", 1, 0 }, { "up", 0, -1 }, { "left", -1, 0 }, { "down", 0, 1 } }
	-- one finger slid across the four arms: each arm's bit alone while the finger is on it
	for i, a in ipairs(arms) do
		touch(cx + math.floor(a[2] * d.w * 0.4), cy + math.floor(a[3] * d.h * 0.4)) wait(3)
		expect(pad() == BIT[a[1]], string.format("the d-pad's %s (%s; pad %x)", a[1], i == 1 and "pressed" or "slid to", pad()))
	end
	touch(cx, cy) wait(3)
	expect(pad() == 0, string.format("the dead centre presses nothing (pad %x)", pad()))
	lift() wait(3)
end

local p = button("pause")
expect(p ~= nil, "PAUSE is listed in the play")
if p then
	touch(p.x + p.w // 2, p.y + p.h // 2) wait(2) lift()
	expect(wait_until(function(s) return s.screen == "pause" end, 30), "PAUSE opens the pause")
	wait(60)
	local ok = button("confirm")
	expect(ok ~= nil and button("back") == nil and state().touch.shown, "the pause's bar: CONFIRM, no BACK (the pause takes none)")
	if ok then
		touch(ok.x + ok.w // 2, ok.y + ok.h // 2) wait(2) lift()
		expect(wait_until(function(s) return s.screen ~= "pause" end, 60), "CONFIRM leaves the pause")
	end
end
log("touch_sim: done")
