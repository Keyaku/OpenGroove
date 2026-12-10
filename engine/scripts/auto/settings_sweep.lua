-- Every settings change a player can make, made the player's way and timed (tests/test_settings_sweep.c runs it under
-- OpenGroove's GPU renderers). Each options page, each tab, each row: an option row through every value (a slider at its
-- ends and middle), staged settings applied with START and kept when asked, then the row put back as it was; on SHADERS
-- every effect picked, then each chosen one's parameters through every value. After each change the next loops are
-- timed: a pass over the budget (SWEEP_BUDGET_MS, default 33: two frames at 60 a second) is a freeze and fails; ALLOW
-- names the rows given more, and why. Last, a round with the shaders on,
-- its frames timed past the loading page (where a choice's cost is measured: SHADERS.md "Cost").
--   bust_a_groove --disc <disc> --auto scripts/auto/settings_sweep.lua

local BUDGET_US = tonumber(env("SWEEP_BUDGET_MS") or "33") * 1000
-- rows whose change is a load the game shows a wait screen for, by their setting: their budget in ms, and why
local ALLOW = {
	language = { ms = 400, why = "the language's text, fonts and art, loaded behind its LOADING wait screen (main.c language_step)" },
}
local REPORT = env("SWEEP_REPORT") ~= nil   -- log every change's slowest pass
local LOOPS = 8
local PAGES = { "system", "controls", "sound", "game", "cheats", "debug", "shaders" }
local ENTER, ESC = string.char(13), string.char(27)

local worst_all, worst_what, changes = 0, "", 0

local function screen_is(name) return function(s) return s.screen == name end end
local function page() return state().page end

-- the next loops' slowest pass after a change (`option` the row's setting, for ALLOW)
local function measure(what, option)
	local allow = option and ALLOW[option]
	local budget = allow and allow.ms * 1000 or BUDGET_US
	local worst = 0
	for _ = 1, LOOPS do
		wait(1)
		local p = state().pass_us or 0
		if p > worst then worst = p end
	end
	changes = changes + 1
	if worst > worst_all then worst_all, worst_what = worst, what end
	if REPORT then log(string.format("%8.2f ms  %s", worst / 1000, what)) end
	expect(worst <= budget, string.format("%s: a pass took %.1f ms (budget %d ms%s)", what, worst / 1000, budget // 1000,
		allow and (": " .. allow.why) or ""))
end

-- a staged change applied (START) and, asked KEEP THESE SETTINGS?, kept
local function settle()
	local p = page()
	if p and p.pending then
		press("start") wait(2)
		p = page()
		if p and p.asking and p.ask == 1 then
			for _ = 1, 3 do
				if page().sub == 2 then break end
				press("right") wait(1)
			end
			press("cross") wait(2)
		end
	end
	p = page()
	if p and p.asking then   -- any other question: its first answer (NO, or CANCEL)
		press("circle") wait(2)
	end
end

local function same_row(i, label)
	local p = page()
	return p and p.rows[i] and p.rows[i].label == label
end

local function sweep_option(i, row, what)
	if row.listed then   -- an engine setting: Right steps it round its values, the last step back to where it was
		if row.count < 2 then return end
		page_point(i) wait(1)
		for k = 1, row.count do
			press("right") wait(1)
			if page() and page().capture then key(ESC) wait(2) return end
			settle()
			if not same_row(i, row.label) then return end   -- the page changed shape (a graphics type hides rows)
			measure(string.format("%s: step %d of %d", what, k, row.count), row.option)
			if page().cursor ~= i then page_point(i) wait(1) end
		end
		return
	end
	if row.slider then
		for _, pm in ipairs({ 0, 1000, 500 }) do
			page_slide(i, pm) wait(1) settle()
			measure(string.format("%s at %d / 1000", what, pm), row.option)
		end
		return
	end
	local n = #row.choices
	if n < 2 then return end
	local orig, seen = row.value, {}
	for c = 1, n do
		page_choose(i, c) wait(1)
		if page() and page().capture then   -- a key row: its places wait for a key, not a value
			key(ESC) wait(2)
			return
		end
		settle()
		if not same_row(i, row.label) then return end   -- the page changed shape (a graphics type hides rows)
		seen[c] = page().rows[i].value
		measure(what .. ": " .. row.choices[c], row.option)
	end
	for c = 1, n do   -- back as it was
		if seen[c] == orig and same_row(i, row.label) then
			page_choose(i, c) wait(1) settle()
			break
		end
	end
end

local function sweep_page(name)
	page_open(name) wait(3)
	local p = page()
	expect(p and p.name == name, "the page " .. name .. " opens")
	if not p then return end
	local tabs = p.tabs > 0 and p.tabs or 1
	for t = 1, tabs do
		if p.tabs > 0 then page_tab(t) wait(2) end
		local i = 1
		while page() and i <= #page().rows do
			local row = page().rows[i]
			local what = name .. (p.tabs > 0 and ("/" .. t) or "") .. "/" .. row.label
			if row.kind == "option" and row.enabled then
				sweep_option(i, row, what)
			elseif name == "shaders" and row.kind == "action" and row.enabled and row.action:match("^shader_") then
				page_point(i) wait(1) press("cross") wait(1) settle()
				measure(what .. " (picked)")
			end
			i = i + 1
		end
	end
	page_close() wait(3)
end

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(30)
for _, name in ipairs(PAGES) do
	sweep_page(name)
end

-- a round with the shaders the sweep left on: its frames past the loading page
key("`") wait(3) type("battle 3 single") wait(1) key(ENTER) wait(5)
-- the loading page lasts its game frames: far more loops than that when they are not paced (the test's own runs)
expect(wait_until(screen_is("battle"), 200000), "a round starts (" .. state().screen .. ")")
for _ = 1, 4 do measure("the round's play, a stretch of " .. LOOPS .. " passes") end
log(string.format("settings sweep: %d changes, the slowest pass %.2f ms (%s)", changes, worst_all / 1000, worst_what))
quit()
