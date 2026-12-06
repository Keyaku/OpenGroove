-- A battle in one screen mode (tests/ui_modes.sh runs it per window size: --battle --single --touch-sim): the touch
-- overlay's buttons inside the screen (the frame without the GL renderer's screen layer), apart from one another and on their sides, the pause reached and left, the quit
-- reaching the menu. The frame is the window's shape through app/view.h's formula (as scripts/auto/ui_modes.lua). With
-- BUST_UI_DIR set the HUD and the pause are shot there with BUST_POLY_DUMP=auto, for tests/ui_modes.sh's polygon checks.
--   BUST_UI_W=1280 BUST_UI_H=720 bust_a_groove --disc <disc> --battle --single --touch-sim --auto scripts/auto/ui_battle.lua

local W, H = tonumber(env("BUST_UI_W")), tonumber(env("BUST_UI_H"))
local DIR = env("BUST_UI_DIR")
expect(W and H and W > 0 and H > 0, "BUST_UI_W and BUST_UI_H name the window's size")
W, H = W or 1024, H or 768

local function frame()
	local fb_h = 256
	local fb_w = math.floor(fb_h * W / H + 0.5)
	local aspect = fb_w / fb_h
	if fb_w * 256 == fb_h * 512 then aspect = (2 / 3) * aspect end
	local vw, vh, ys = math.floor(aspect * 384 + 0.5), 256, 0
	if vw < 512 then
		vw = 512
		vh = math.floor(512 * (2 / 3) / aspect + 0.5)
		ys = (vh - 256) // 2
	end
	return { w = vw, h = vh, top = -ys, bottom = -ys + vh }
end
local F = frame()
log(string.format("ui: window %dx%d -> frame %d wide, lines %d..%d", W, H, F.w, F.top, F.bottom))
local TOL = 2

local function overlap(a, b)
	return a.x < b.x + b.w and b.x < a.x + a.w and a.y < b.y + b.h and b.y < a.y + a.h
end

local function check_overlay(tag, want_pause)
	local list = {}
	local names = {}
	for _, t in ipairs(state().touch) do list[#list + 1] = t names[t.name] = t end
	for _, n in ipairs({ "dpad", "triangle", "square", "circle", "cross" }) do expect(names[n] ~= nil, tag .. ": the overlay has " .. n) end
	if want_pause ~= nil then expect((names.pause ~= nil) == want_pause, tag .. ": PAUSE listed = " .. tostring(want_pause)) end
	-- the buttons' extent: the screen's on the screen layer (the GL renderer: the buttons keep the screen's edges, outside a
	-- picture that does not fill it), else the frame's
	local sc = state().touch.screen
	local E = sc and { w = sc.x + sc.w, left = sc.x, top = sc.y, bottom = sc.y + sc.h } or { w = F.w, left = 0, top = F.top, bottom = F.bottom }
	for _, t in ipairs(list) do
		expect(t.w > 0 and t.h > 0, string.format("%s: %s has a size", tag, t.name))
		expect(t.x >= E.left - TOL and t.x + t.w <= E.w + TOL, string.format("%s: %s x %d..%d inside %d..%d", tag, t.name, t.x, t.x + t.w, E.left, E.w))
		expect(t.y >= E.top - TOL and t.y + t.h <= E.bottom + TOL, string.format("%s: %s y %d..%d inside the lines %d..%d", tag, t.name, t.y, t.y + t.h, E.top, E.bottom))
	end
	for i = 1, #list do
		for j = i + 1, #list do
			expect(not overlap(list[i], list[j]), string.format("%s: %s and %s overlap", tag, list[i].name, list[j].name))
		end
	end
	local d, mid = names.dpad, (E.left + E.w) / 2
	if d then expect(d.x + d.w / 2 < mid, tag .. ": the d-pad is on the left") end
	for _, n in ipairs({ "triangle", "square", "circle", "cross" }) do
		local t = names[n]
		if t then expect(t.x + t.w / 2 > mid, tag .. ": " .. n .. " is on the right") end
	end
	-- the buttons sit in the lower part, PAUSE in the upper corner
	if d then expect(d.y + d.h / 2 > E.top + (E.bottom - E.top) / 2, tag .. ": the d-pad is in the lower half") end
	if names.pause then expect(names.pause.y + names.pause.h / 2 < E.top + (E.bottom - E.top) / 2, tag .. ": PAUSE is in the upper half") end
	return #list
end

local function snap(name)
	if DIR then shot(DIR .. "/" .. name .. ".png") wait(2) end
end

expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.tick > 250 end, 4000), "the battle starts and runs")
local s = state()
expect(s.battle ~= nil and s.battle.players ~= nil and #s.battle.players == 2, "two dancers")
check_overlay("battle", true)
snap("battle")
wait(120)
check_overlay("battle later", true)

-- the pause
press("start")
expect(wait_until(function(x) return x.screen == "pause" end, 200), "Start pauses")
wait(30)
snap("pause")
-- the pause stops the round (the beat counter, the dancers); the vblank tick itself keeps counting (main.c battle_game_frame)
local b0 = state().battle
local beat0, pos0 = b0.beat, b0.players[1].pos[1]
wait(30)
local b1 = state().battle
expect(b1.beat == beat0 and b1.players[1].pos[1] == pos0, "the pause holds the round (beat " .. beat0 .. " -> " .. b1.beat .. ")")
-- QUIT: the dialog's last row, after its 30-frame hold; a --battle --single round is Free Play's, so it goes
-- back to the 1P select (MENUS.md "Esc and the prompts")
press("down") wait(5) press("down") wait(5)
wait(30)
press("start")
expect(wait_until(function(x) return x.screen == "select" end, 900), "QUIT goes back to the 1P select (" .. state().screen .. ")")
log("ui: done, left on " .. state().screen)
quit()
