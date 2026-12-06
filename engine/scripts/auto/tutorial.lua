-- The Tutorial through the real game loop (.claude/docs/engine/TUTORIAL.md): practice's select, R1 to the Tutorial, the
-- roulette, the first part with its lessons (the round standing under each: the tick does not move), the opponent coming
-- in, the second part with the dodge and the attack, and the end prompt's RESTART TUTORIAL.
--   bust_a_groove --disc <disc> --auto scripts/auto/tutorial.lua

local function screen_is(name) return function(s) return s.screen == name end end
local ENTER = string.char(13)
local function cmd(line) key("`") wait(3) type(line) wait(1) key(ENTER) wait(2) key("`") wait(3) end
local PAGE = { HUD = 0, FREEZE = 1, GAUGE = 2, SECOND = 3, ATTACKS = 4, ENEMY = 5, RESET = 6, DODGE = 7, ATTACK = 8, SOLO = 9, FINAL = 10 }
local HUD = { BAR = 1, GAUGE = 2, STOCK = 4, ENEMY = 8 }

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200)
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end
expect(to_row(3), "the cursor reaches PRACTICE")
press("start")
expect(wait_until(screen_is("select"), 900), "practice's select")
wait(200)
expect(not state().select.tutorial, "the select opens in practice")
press("r1") wait(20)
expect(state().select.tutorial, "R1: the Tutorial")
press("down") wait(30)
local own = state().select.slot
press("cross") wait(4)
expect(state().select.roulette and state().select.opponent >= 0, "the confirm starts the roulette")
local seen, last = 0, -1
for _ = 1, 30 do
	local o = state().select.opponent
	if o ~= last then seen = seen + 1 last = o end
	wait(2)
end
expect(seen >= 5, "the roulette turns (" .. seen .. " dancers in 60 passes)")
expect(state().select.slot == own, "the own dancer stays")
expect(wait_until(screen_is("battle"), 4000), "the Tutorial's round")
expect(state().tutorial ~= nil and state().tutorial.part == 1, "its first part")
expect(state().tutorial.hud == HUD.BAR, "the bare HUD (" .. state().tutorial.hud .. ")")
cmd("auto good")

-- a lesson: its page, the round standing under it, then the press that takes it away
local function lesson(page, name, button, limit)
	expect(wait_until(function(s) return s.tutorial and s.tutorial.frozen and s.tutorial.page == page end, limit or 6000),
		"the lesson " .. name .. " (page " .. tostring(state().tutorial and state().tutorial.page) .. ")")
	local t0 = state().battle.tick
	wait(40)
	expect(state().battle.tick == t0, name .. ": the round stands (" .. t0 .. " -> " .. state().battle.tick .. ")")
	expect(state().tutorial.fade == 15, name .. ": faded in")
	press(button or "cross")
	wait(2)
end

lesson(PAGE.HUD, "HUD")
expect(wait_until(function(s) return s.tutorial and not s.tutorial.frozen end, 200), "the round goes on")
lesson(PAGE.FREEZE, "FREEZE", nil, 12000)
lesson(PAGE.GAUGE, "GAUGE", nil, 200)
expect(state().battle.players[1].level == 1, "the gauge at level 2")
expect(state().tutorial.hud == HUD.BAR + HUD.GAUGE, "the gauge shows")
lesson(PAGE.SECOND, "SECOND", nil, 12000)
lesson(PAGE.ATTACKS, "ATTACKS", nil, 12000)
lesson(PAGE.ENEMY, "ENEMY", nil, 200)
expect(state().tutorial.hud == HUD.BAR + HUD.GAUGE + HUD.STOCK + HUD.ENEMY, "the whole HUD and the bar")
lesson(PAGE.RESET, "RESET", nil, 200)
expect(wait_until(function(s) return s.tutorial and s.tutorial.part == 2 end, 200), "the second part")
expect(state().battle.tick < 100, "the round from its start (" .. state().battle.tick .. ")")
lesson(PAGE.DODGE, "DODGE", "square", 4000)
lesson(PAGE.ATTACK, "ATTACK", "triangle", 1000)
lesson(PAGE.SOLO, "SOLO", nil, 6000)
lesson(PAGE.FINAL, "FINAL", nil, 200)
cmd("end win")
expect(wait_until(screen_is("free_prompt"), 3000), "the end prompt (" .. state().screen .. ")")
wait(40)
press("cross")
expect(wait_until(function(s) return s.screen == "battle" and s.tutorial and s.tutorial.part == 1 end, 600), "RESTART TUTORIAL: the first part again")
quit()
