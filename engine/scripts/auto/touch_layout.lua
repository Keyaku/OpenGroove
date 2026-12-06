-- The touch layout editor (CONTROLS > TOUCH LAYOUT; .claude/docs/engine/CONTROLLERS.md "The layout editor"), opened
-- at the start by BUST_TOUCH_EDIT=1 in a battle: a finger on the d-pad presses nothing there, a drag moves it by the
-- finger's move, Back closes the editor and keeps the place, and the d-pad presses there afterwards.
--   BUST_TOUCH_EDIT=1 bust_a_groove --disc <disc> --battle --touch-sim --auto scripts/auto/touch_layout.lua
--   (BUST_MOBILE_SIM=2 on a desktop: a phone's screen layer; on a phone, BUST_TOUCH_EDIT and BUST_AUTO in env.txt)
local function button(name) for _, b in ipairs(state().touch) do if b.name == name then return b end end end
wait_until(function(s) return s.battle and s.battle.tick and s.battle.tick >= 60 end, 3000)
touch(1, 1) wait(2) lift() wait(10)   -- the touch path on: a script without a touch leaves it off
local d = button("dpad")
expect(d ~= nil, "the editor shows the d-pad")
log(string.format("before: dpad %d,%d %dx%d screen %s", d.x, d.y, d.w, d.h, tostring(state().screen)))
local pad0 = state().battle.pad
touch(d.x + d.w // 2, d.y + d.h // 2) wait(3)
expect(state().battle.pad == pad0, "a finger on the d-pad in the editor presses nothing")
touch(d.x + d.w // 2 + 60, d.y + d.h // 2 - 40) wait(3)
lift() wait(3)
local m = button("dpad")
log(string.format("after the drag: dpad %d,%d %dx%d", m.x, m.y, m.w, m.h))
expect(math.abs((m.x - d.x) - 60) <= 2 and math.abs((m.y - d.y) + 40) <= 2 and math.abs(m.w - d.w) <= 1, "the drag moved the d-pad by the finger's move")   -- the listing rounds each edge to drawing units
press("circle") wait(5)
local k = button("dpad")
expect(k and k.x == m.x and k.y == m.y, "closed with Back: the layout stays")
touch(k.x + k.w // 6, k.y + k.h // 2) wait(3)
expect(state().battle.pad ~= pad0, "and the d-pad presses again where it now is")
lift() wait(2)
quit()
