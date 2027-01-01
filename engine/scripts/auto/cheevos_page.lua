-- EXTRA's RETROACHIEVEMENTS page through the real game loop, against a test's own server (tests/test_cheevos_game.c), on the
-- login an earlier run kept: the page lists the set, a press on an achievement shows it as a notice, LOG OUT behind its
-- question empties the page and deletes the kept login.
--   BUST_RA_HOST=http://127.0.0.1:PORT bust_a_groove --disc <disc> --auto scripts/auto/cheevos_page.lua

local function on(name) return function(s) return s.screen == name end end
local function menu_row(n)
	for _ = 1, 16 do
		local m = state().menu
		if m and m.cursor == n then return true end
		press("down") wait(10)
	end
	return false
end
local function row_of(action)
	for i, r in ipairs(state().page.rows) do
		if r.action == action then return i end
	end
end
local function page_row(action)
	for _ = 1, 80 do
		local at = row_of(action)
		if not at then return false end
		if state().page.cursor == at then return true end
		press("down") wait(6)
	end
	return false
end
local function listed()
	local n = 0
	for _, r in ipairs(state().page.rows) do
		if r.action:match("^ra_%d") then n = n + 1 end
	end
	return n
end

expect(wait_until(on("title"), 4000), "the title")
expect(wait_until(function(s) return s.cheevos > 0 end, 3000), "the kept login loads the set (" .. tostring(state().cheevos) .. ")")
local set = state().cheevos
wait(80) press("start")
expect(wait_until(on("menu"), 900), "the menu")
wait(200)
expect(menu_row(1), "the first row")
press("up") wait(15)
press("cross")
expect(wait_until(function(s) return s.menu and s.menu.name == "extra" end, 300), "the EXTRA list")
wait(30)
expect(menu_row(5), "EXTRA's fifth row")
press("cross")
expect(wait_until(function(s) return s.screen == "page" and s.page and s.page.name == "retroachievements" end, 300),
	"RETROACHIEVEMENTS opens (" .. state().screen .. ")")
wait(20)
expect(listed() == set, "a row for each achievement (" .. listed() .. " of " .. set .. ")")
expect(state().page.rows[1].kind == "header" and state().page.rows[1].label == "LOGGED IN AS PLAYER", "the login's heading (" .. state().page.rows[1].label .. ")")
expect(page_row("ra_401"), "the cursor reaches an achievement")
press("cross") wait(20)
local picture = env("BUST_RA_SHOT")   -- the notice with its badge, for the test to look at
if picture then shot(picture) wait(2) end
expect(page_row("ra_logout"), "the cursor reaches LOG OUT")
press("cross")
expect(wait_until(function(s) return s.page and s.page.asking end, 100), "LOG OUT asks first")
expect(state().page.sub == 1, "on NO")
press("cross") wait(20)
expect(not state().page.asking and listed() == set and state().cheevos == set, "NO: nothing changed")
press("cross")
expect(wait_until(function(s) return s.page and s.page.asking end, 100), "asked again")
press("right") wait(6)
if state().page.sub ~= 2 then press("down") wait(6) end
expect(state().page.sub == 2, "YES under the cursor (" .. state().page.sub .. ")")
press("cross")
expect(wait_until(function(s) return s.page and not s.page.asking and listed() == 0 and s.cheevos == 0 end, 200), "YES: the list is gone")
expect(#state().page.rows >= 1 and state().page.rows[1].label == "LOGGED OUT", "the page says so (" .. state().page.rows[1].label .. ")")
expect(row_of("ra_user") and row_of("ra_pass") and row_of("ra_login"), "and offers the login again")
log("cheevos: logged out")
quit()
