-- The front end in one screen mode (tests/ui_modes.sh runs it per window size with --touch-sim, which lists the bottom bar's
-- buttons in state().touch): the title, the main menu, the 1P / versus / practice selects, the options list and
-- each of its pages. At every screen with a bar the bar's numbers are asserted against the frame the window's shape gives
-- (app/view.h's formula, repeated here from the numbers): the buttons inside the frame and on its visible bottom, CONFIRM
-- at the left edge and BACK at the right edge (8 in), HELP between them and centred, nothing overlapping. A screen the
-- navigation did not reach is a failure; the run's exit code is the verdict, `ui: ...` lines the record.
--   BUST_UI_W=1280 BUST_UI_H=720 [BUST_UI_DIR=/tmp/x] bust_a_groove --disc <disc> --touch-sim --auto scripts/auto/ui_modes.lua
-- BUST_UI_DIR set: shot() each screen there with BUST_POLY_DUMP=auto, for tests/ui_modes.sh's polygon checks.

local ENTER, BS = string.char(13), string.char(8)
local W, H = tonumber(env("BUST_UI_W")), tonumber(env("BUST_UI_H"))
local DIR = env("BUST_UI_DIR")
expect(W and H and W > 0 and H > 0, "BUST_UI_W and BUST_UI_H name the window's size")
W, H = W or 1024, H or 768

-- the frame in console units: the picture's shape, 256 lines tall at the render scale 1 the matrix sets
local function frame()
	local fb_h = 256
	local fb_w = math.floor(fb_h * W / H + 0.5)
	local aspect = fb_w / fb_h
	if fb_w * 256 == fb_h * 512 then aspect = (2 / 3) * aspect end   -- the console's own shape: anamorphic pixels
	local vw, vh, ys = math.floor(aspect * 384 + 0.5), 256, 0
	if vw < 512 then
		vw = 512
		vh = math.floor(512 * (2 / 3) / aspect + 0.5)
		ys = (vh - 256) // 2
	end
	return { w = vw, h = vh, top = -ys, bottom = -ys + vh, xs = (vw - 512) // 2 }
end
local F = frame()
log(string.format("ui: window %dx%d -> frame %d wide, lines %d..%d", W, H, F.w, F.top, F.bottom))

local TOL = 2   -- the framebuffer's rounding of the picture's shape
local function near(a, b) return math.abs(a - b) <= TOL end

local function buttons()
	local b = {}
	for _, t in ipairs(state().touch) do b[t.name] = t end
	return b
end

-- the bottom bar's numbers; `must` the names that have to be there
local function check_bar(tag, must)
	local b = buttons()
	local n = 0
	for _, name in ipairs(must) do expect(b[name] ~= nil, tag .. ": the bar has " .. name) end
	for name, t in pairs(b) do
		if name == "confirm" or name == "back" or name == "help" then
			n = n + 1
			expect(t.x >= 0 and t.x + t.w <= F.w + TOL, string.format("%s: %s x %d..%d inside the frame 0..%d", tag, name, t.x, t.x + t.w, F.w))
			expect(t.y >= F.top and t.y + t.h <= F.bottom + TOL, string.format("%s: %s y %d..%d inside the lines %d..%d", tag, name, t.y, t.y + t.h, F.top, F.bottom))
			expect(near(t.y + t.h, F.bottom), string.format("%s: %s sits on the visible bottom (%d, want %d)", tag, name, t.y + t.h, F.bottom))
			expect(t.w >= 60 and t.h >= 24, string.format("%s: %s is %d x %d", tag, name, t.w, t.h))
		end
	end
	if n == 0 then return false end
	local l = b.confirm
	local ap = b.apply   -- SYSTEM's APPLY: on the title band, inside the frame, clear of the bar
	if ap then
		expect(ap.x >= 0 and near(ap.x + ap.w, F.w - 8), string.format("%s: APPLY at the band's right end, 8 in (right %d, want %d)", tag, ap.x + ap.w, F.w - 8))
		expect(l == nil or ap.y + ap.h <= l.y, tag .. ": APPLY is clear of the bar")
	end
	local r = b.back
	if l then expect(near(l.x, 8), string.format("%s: CONFIRM at the left edge, 8 in (x %d)", tag, l.x)) end
	if r then expect(near(r.x + r.w, F.w - 8), string.format("%s: BACK at the right edge, 8 in (right %d, want %d)", tag, r.x + r.w, F.w - 8)) end
	if l and r then expect(l.x + l.w < r.x, tag .. ": CONFIRM and BACK do not overlap") end
	local h = b.help
	if h and l and r then
		expect(l.x + l.w <= h.x and h.x + h.w <= r.x, string.format("%s: HELP %d..%d between %d and %d", tag, h.x, h.x + h.w, l.x + l.w, r.x))
		local mid = ((l.x + l.w) + r.x) / 2
		expect(math.abs(h.x + h.w / 2 - mid) <= 4, string.format("%s: HELP centred (%.1f, middle %.1f)", tag, h.x + h.w / 2, mid))
	end
	if l and r and l.y then expect(l.y == r.y and l.h == r.h, tag .. ": the buttons share a line") end
	return true
end

local function on(...)
	local names = { ... }
	return function(s) for _, n in ipairs(names) do if s.screen == n then return true end end return false end
end
local function snap(name)
	if DIR then shot(DIR .. "/" .. name .. ".png") wait(2) end
end
local function to_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end
local function to_menu()
	for _ = 1, 8 do
		local m = state().menu
		if state().screen == "menu" and m and m.name == "main" then return true end
		key(BS) wait(30)
		if state().screen == "quit" then key(BS) wait(10) end
	end
	return state().screen == "menu"
end

-- the title
expect(wait_until(on("title"), 4000), "the title")
wait(90)
expect(next(buttons()) == nil, "the title shows no touch buttons (a tap anywhere starts)")
snap("title")
press("start")
expect(wait_until(on("menu"), 900), "the menu")
wait(260)
log("ui: settled")   -- the transitions are over: a text past the frame's edge from here on is a finding
snap("menu")
local m = state().menu
expect(m and m.name == "main" and m.cursor >= 1, "the main menu's cursor")
for i = 1, 6 do press("down") wait(10) local c = state().menu and state().menu.cursor expect(c and c >= 1 and c <= 12, "the cursor stays in the list (" .. tostring(c) .. ")") end
for i = 1, 6 do press("up") wait(10) end
check_bar("menu", {})

-- the selects
for _, sel in ipairs({ { 1, "select", "1P select" }, { 3, "select", "practice select" }, { 2, "versus", "versus select" } }) do
	if to_row(sel[1]) then
		press("start")
		if wait_until(on(sel[2]), 900) then
			wait(260)
			check_bar(sel[3], {})
			for _ = 1, 4 do press("down") wait(12) end
			for _ = 1, 4 do press("up") wait(12) end
			if sel[2] == "versus" then press("right") wait(12) press("right") wait(12) press("down") wait(12) check_bar(sel[3] .. " moved", {}) end
			snap((sel[3]:gsub("%s", "_")))
			if sel[2] == "versus" then   -- Start + Select leaves the versus select (Back puts up a leave tag first)
				hold("select") wait(2) press("start") wait(2) release("select")
				wait_until(on("menu"), 600)
			else
				key(BS) wait(60)
				if state().screen == "quit" then key(BS) wait(10) end
			end
		else expect(false, sel[3] .. " opens (" .. state().screen .. ")") end
	else expect(false, "the cursor reaches row " .. sel[1]) end
	expect(to_menu(), "back on the main menu after the " .. sel[3])
	wait(40)
end

-- the options list and its pages
expect(to_row(4), "the cursor reaches OPTION")
press("start") wait(60)
m = state().menu
expect(state().screen == "menu" and m and m.name == "options", "the options list opens in place")
expect(check_bar("options list", { "confirm", "back" }), "the options list has a bar")
snap("options")
local pages = 0
for row = 1, 8 do
	m = state().menu
	if state().screen == "menu" and m and m.name == "options" and to_row(row) then
		key(ENTER) wait(70)
		local s = state().screen
		if s ~= "menu" then
			pages = pages + 1
			expect(s == "options" or s == "saves" or s == "page", "row " .. row .. " opens a page (" .. s .. ")")
			local tag = "options row " .. row .. " (" .. s .. ")"
			expect(check_bar(tag, { "confirm", "back" }), tag .. " has a bar")
			for _ = 1, 8 do press("down") wait(10) end
			check_bar(tag .. " walked", { "confirm", "back" })
			snap("options_row" .. row)
			for _ = 1, 4 do press("up") wait(10) end
			check_bar(tag .. " walked up", { "confirm", "back" })
			key(BS) wait(50)
			if state().screen == "quit" then key(BS) wait(10) end
			wait(20)
		end
	end
end
expect(pages >= 3, "the options list opened its pages (" .. pages .. ")")
expect(to_menu(), "back on the main menu after the options")
log("ui: done " .. pages .. " pages")
quit()
