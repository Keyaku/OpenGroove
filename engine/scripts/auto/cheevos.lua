-- RetroAchievements through the real game loop, against a test's own server (tests/test_cheevos_game.c; BUST_RA_HOST):
-- the login typed on EXTRA's page, the set loaded, the 1P select left with costume B, a Story round in play for a few bars, then the
-- console's forced win and the run's next round. What unlocked is the game's log (`ra: unlocked ID`), read by the test.
--   BUST_RA_HOST=http://127.0.0.1:PORT BUST_RA_PASSWORD=x bust_a_groove --disc <disc> --auto scripts/auto/cheevos.lua

local function on(name) return function(s) return s.screen == name end end
local ENTER = string.char(13)
local function cmd(line) key("`") wait(3) type(line) wait(1) key(ENTER) wait(2) key("`") wait(3) end
local function to_row(n)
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
-- a field's text as typed, with a line after it while it is typed into
local function label(action)
	local at = row_of(action)
	local r = at and state().page.rows[at]
	return r and (r.text .. (r.field == 2 and "_" or "")) or ""
end

expect(wait_until(on("title"), 4000), "the title")
expect(state().cheevos == -1, "no client before a login (" .. tostring(state().cheevos) .. ")")
wait(80) press("start")
expect(wait_until(on("menu"), 900), "the menu")
wait(200)
-- the login, typed on EXTRA's page
expect(to_row(1), "the first row")
press("up") wait(15)
press("cross")
expect(wait_until(function(s) return s.menu and s.menu.name == "extra" end, 300), "the EXTRA list")
wait(30)
expect(to_row(5), "EXTRA's fifth row")
press("cross")
expect(wait_until(function(s) return s.screen == "page" and s.page and s.page.name == "retroachievements" end, 300), "RETROACHIEVEMENTS opens")
wait(20)
expect(state().page.rows[1].label == "NOT LOGGED IN" and row_of("ra_login") and not state().page.rows[row_of("ra_login")].enabled,
	"not logged in: LOG IN waits for a name and a password")
expect(page_row("ra_user"), "the cursor reaches USER")
press("cross") wait(6)
type("Player") wait(6)
expect(label("ra_user") == "Player_", "the name as typed, its capitals and small letters kept (" .. label("ra_user") .. ")")
type("x") wait(4) key(string.char(8)) wait(6)
expect(label("ra_user") == "Player_", "Backspace takes a letter back (" .. label("ra_user") .. ")")
key(ENTER) wait(6)
type("secret") wait(6)
expect(label("ra_user") == "Player" and label("ra_pass") == "******_", "Enter goes on to the password, shown as stars (" .. label("ra_pass") .. ")")
key(ENTER) wait(6)
expect(label("ra_pass") == "******" and state().screen == "page", "Enter ends the typing, the page stays")
expect(page_row("ra_login"), "the cursor reaches LOG IN")
press("cross")
expect(wait_until(function(s) return s.cheevos > 0 end, 3000), "the login loads the set (" .. tostring(state().cheevos) .. ")")
log("cheevos: " .. state().cheevos .. " achievements")
expect(wait_until(function(s) return s.page and s.page.rows[1].label == "LOGGED IN AS PLAYER" end, 100), "the page follows (" .. state().page.rows[1].label .. ")")
press("circle")
expect(wait_until(function(s) return s.screen == "menu" and s.menu and s.menu.name == "extra" end, 300), "back on EXTRA")
wait(30) press("circle")
expect(wait_until(function(s) return s.screen == "menu" and s.menu and s.menu.name == "main" end, 300), "back on the main menu")
wait(60)
expect(to_row(1), "the 1P row")
press("start")
expect(wait_until(on("select"), 900), "the select")
wait(200)
hold("select") wait(2) press("cross") wait(2) release("select")
expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.phase == 0 and s.battle.tick > 780 end, 20000), "a Story round in play")
local first = state().battle.stage
cmd("end win")
expect(wait_until(function(s) return s.screen == "battle" and s.battle and s.battle.phase == 0 and s.battle.stage ~= first and s.battle.tick > 20 end, 20000),
	"the run's next round")
log("cheevos: the run went on")
quit()
