-- The SHADERS page's BENCHMARK (.claude/docs/engine/SHADERS.md "Cost"): off while no effect is chosen; with one, Start
-- asks first (NO measures nothing), YES opens the test's screen, which runs to the frame rates with and without the
-- effects, and OK closes it; BACK stops a test under way. Nothing is measured anywhere else: a round started after it
-- loads behind its page with every pass short.
--   bust_a_groove --disc <disc> [--settings FILE] --auto scripts/auto/shader_benchmark.lua
local function screen_is(name) return function(s) return s.screen == name end end
local function page() return state().page end
local ASK_BENCHMARK = 4   -- option_page.h BUST_PAGE_ASK_BENCHMARK
local PAGE_PASS_US = 250000   -- a loading page's pass far over a frame's: something measured there

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(30)
page_open("shaders") wait(5)
expect(page() and page().name == "shaders", "the SHADERS page opens")

-- no effect chosen: BENCHMARK is off, Start does nothing
press("start") wait(5)
expect(not page().asking and not state().shader_test, "no effect: Start asks nothing")

-- an effect picked: Start asks; NO measures nothing
local picked = false
for i, row in ipairs(page().rows) do
	if row.kind == "action" and row.enabled and row.action:match("^shader_%d") and row.label:upper():find("CEL") then
		page_point(i) wait(1) press("cross") wait(30) picked = true
		break
	end
end
expect(picked, "an effect picked on the page")
press("start") wait(5)
expect(page().asking and page().ask == ASK_BENCHMARK, "BENCHMARK asks first")
press("cross") wait(5)
expect(not page().asking and not state().shader_test, "NO: nothing measured")

-- YES: the test's screen, its steps, the frame rates, OK
press("start") wait(5)
press("down") wait(2) press("cross") wait(2)
expect(state().shader_test ~= nil, "YES: the test's screen")
local seen, worst = {}, 0
expect(wait_until(function(s)
	local t = s.shader_test
	if t then seen[t.stage] = true end
	if s.pass_us and s.pass_us > worst then worst = s.pass_us end
	return t and (t.stage == "done" or t.stage == "failed")
end, 20000), "the test ends")
local t = state().shader_test
expect(t and t.stage == "done", "the test measured (" .. (t and t.stage or "closed") .. ")")
expect(t and t.fps_with > 0 and t.fps_without > 0, "both rates")
expect(seen.loading and seen.without and seen.with, "its steps shown as they run")
log(string.format("shader benchmark: %d frames a second with the effects, %d without%s; the slowest pass %.1f ms",
	t and t.fps_with or 0, t and t.fps_without or 0, t and t.slow and " (slow)" or "", worst / 1000))
press("cross") wait(5)
expect(not state().shader_test and page() and page().name == "shaders", "OK: back on the page")

-- BACK stops a test under way
press("start") wait(5)
press("down") wait(2) press("cross") wait(2)
expect(wait_until(function(s) return s.shader_test and s.shader_test.stage == "without" end, 3000), "a second test under way")
press("circle") wait(5)
expect(not state().shader_test and page() and page().name == "shaders", "BACK: the test stopped, the page again")

-- a round after it: nothing measured behind its loading page
press("circle") wait(10)
expect(wait_until(screen_is("menu"), 300), "the menu again (" .. state().screen .. ")")
wait(60) press("start")
for _ = 1, 40 do
	local s = state().screen
	if s == "loading" or s == "battle" then break end
	wait(30) press("start")
end
expect(wait_until(screen_is("loading"), 600), "the loading page (" .. state().screen .. ")")
local page_worst = 0
expect(wait_until(function(s)
	if s.screen == "loading" and s.pass_us and s.pass_us > page_worst then page_worst = s.pass_us end
	return s.screen == "battle"
end, 3000), "the round (" .. state().screen .. ")")
log(string.format("shader benchmark: the loading page's slowest pass %.1f ms", page_worst / 1000))
expect(page_worst < PAGE_PASS_US, string.format("no measurement behind the loading page (a pass of %.1f ms)", page_worst / 1000))
quit()
