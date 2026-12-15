-- The debug buttons (EXTRA > DEBUG > DEBUG BUTTONS; .claude/docs/engine/TESTING.md "Debug buttons"), on in the settings file
-- (debug_touch 1) of a debug build: listed at the top left in a battle; A/B flips TEXTURE UPSCALING between OFF and AUTO
-- and back; METHOD steps the console's `upscale method` twice ("debug: method upscale method ..."); CONSOLE opens the box (live, the game running under it) and closes it; FREEZE stops the battle, a second
-- tap lets it run; CONSOLE opens the console over the frozen battle as its key does, and closes it, the battle resuming. The engine's lines say what A/B and CONSOLE did ("debug: ab ...", "debug: console", "debug: console
-- closed").
--   BUST_MOBILE_SIM=2 bust_a_groove --disc <disc> --battle --touch-sim --auto scripts/auto/debug_touch.lua
local function button(name) for _, b in ipairs(state().touch) do if b.name == name then return b end end end
local function tap(b) touch(b.x + b.w // 2, b.y + b.h // 2) wait(2) lift() wait(4) end
wait_until(function(s) return s.battle and s.battle.tick and s.battle.tick >= 60 end, 3000)
touch(1, 1) wait(2) lift() wait(10)   -- the touch path on: a script without a touch leaves it off
local c, f, ab, m, p = button("debug_console"), button("debug_freeze"), button("debug_ab"), button("debug_method"), button("pause")
expect(c and f and ab and m, "the debug buttons are listed")
log(string.format("console %d,%d %dx%d  freeze %d,%d  ab %d,%d %dx%d  method %d,%d %dx%d", c.x, c.y, c.w, c.h, f.x, f.y, ab.x, ab.y, ab.w, ab.h,
	m.x, m.y, m.w, m.h))
expect(not p or m.x + m.w <= p.x, "left of PAUSE")
local pad0 = state().battle.pad
tap(ab)
expect(state().battle.pad == pad0, "a debug button presses nothing of the game")
tap(m)
tap(m)
expect(state().battle.pad == pad0, "METHOD presses nothing of the game")
tap(ab)
console("live on")
tap(c)
wait(10)
tap(c)
wait(10)
tap(f)
local t0 = state().battle.tick
wait(30)
local t1 = state().battle.tick
expect(t1 - t0 <= 2, "FREEZE stops the battle (tick " .. t0 .. " -> " .. t1 .. ")")
tap(f)
wait(30)
expect(state().battle.tick > t1 + 20, "a second FREEZE lets it run (" .. t1 .. " -> " .. state().battle.tick .. ")")
-- the console as it opens by default: over a frozen battle; CONSOLE again closes it and the battle runs on
console("live off")
wait(4)
tap(c)
local u0 = state().battle.tick
wait(30)
expect(state().battle.tick - u0 <= 2, "CONSOLE opens the console over the frozen battle (" .. u0 .. " -> " .. state().battle.tick .. ")")
tap(c)
local u1 = state().battle.tick
wait(30)
expect(state().battle.tick > u1 + 20, "CONSOLE again closes it, the battle running on (" .. u1 .. " -> " .. state().battle.tick .. ")")
quit()
