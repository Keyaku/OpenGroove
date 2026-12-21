-- SYSTEM's GAME DATA row and the page it opens (app/packs_page.h), through the real game loop: the packs of the packs'
-- folder listed with the one being played marked; FOLDER given a folder without a pack (not kept), then one with packs
-- (kept, its copy of an imported pack left out), then forgotten; another pack chosen behind its question, the run ending
-- where the game would start again on it (tests/test_game_data.c reads the remembered pack).
--   BUST_PACKS_DIR=DIR BUST_PICK_FOLDER=EMPTY:KEPT bust_a_groove --pack DIR/A.bustpak --auto scripts/auto/game_data.lua

local function on(name) return function(s) return s.screen == name end end
-- Confirm by the keyboard's key: the pad's confirm button is the edition's (Cross, or Circle on the Japanese disc)
local function confirm() key(string.char(13)) end
local function page() return state().page end
local function row_where(f)
	for i, r in ipairs(page().rows) do
		if f(r) then return i end
	end
end
local function cursor_to(i)
	for _ = 1, 80 do
		if page().cursor == i then return true end
		press("down") wait(6)
	end
	return false
end

expect(wait_until(on("title"), 4000), "the title")
wait(80) press("start")
expect(wait_until(on("menu"), 900), "the menu")
wait(200)
page_open("system")
expect(wait_until(function(s) return s.page and s.page.name == "system" end, 300), "SYSTEM opens (" .. state().screen .. ")")
wait(20)
local disc
for tab = 1, 8 do
	disc = row_where(function(r) return r.option == "game_data" or r.action == "game_data" end)
	if disc then break end
	press("r1") wait(20)
end
expect(disc, "SYSTEM has the GAME DATA row")
expect(cursor_to(disc), "the cursor reaches GAME DATA")
confirm()
expect(wait_until(function(s) return s.page and s.page.name == "game_data" end, 300), "Confirm on the row opens GAME DATA (" .. state().screen .. ")")
wait(20)
local packs, played, other
local function count()
	packs, played, other = 0, nil, nil
	for i, r in ipairs(page().rows) do
		if r.action:match("^gd_%d") then
			packs = packs + 1
			if r.marked then played = i elseif r.enabled then other = i end   -- the last: past a row of the same label
		end
	end
	return packs
end
local function folder() return row_where(function(r) return r.action == "gd_folder" end) end
local function label(text) return row_where(function(r) return r.label == text end) end
expect(count() == 3 and label("IMPORTED PACKS") == 1 and label("IMPORT GAME DATA"), "IMPORTED PACKS lists three; IMPORT GAME DATA is a row (" .. packs .. ")")
expect(folder() and page().rows[folder()].text == "NOT SET" and not label("FORGET THE FOLDER"), "no folder chosen: NOT SET")
-- a folder without a pack: said, and not kept
expect(cursor_to(folder()), "the cursor reaches FOLDER")
confirm() wait(60)
expect(page().rows[folder()].text == "NOT SET" and count() == 3, "a folder without a pack is not kept (" .. page().rows[folder()].text .. ")")
-- a folder with a copy of an imported pack and a pack of its own: kept, the copy left out
expect(cursor_to(folder()), "the cursor on FOLDER again")
confirm()
expect(wait_until(function(s) return s.page and s.page.rows[folder()] and s.page.rows[folder()].text == "kept" end, 300), "a folder with packs is kept, named by FOLDER")
wait(20)
expect(count() == 4 and label("ORIGINAL") and not label("MODS"), "its one new pack under ORIGINAL, its copy of an imported one left out (" .. packs .. ")")
local forget = label("FORGET THE FOLDER")
expect(forget and cursor_to(forget), "the cursor reaches FORGET THE FOLDER")
confirm()
expect(wait_until(function(s) return s.page and s.page.asking end, 100), "forgetting asks first")
press("right") wait(6)
if page().sub ~= 2 then press("down") wait(6) end
expect(page().sub == 2, "YES under the cursor")
confirm()
expect(wait_until(function(s) return s.page and not s.page.asking and s.page.rows[folder()].text == "NOT SET" end, 300), "forgotten: NOT SET again")
wait(20)
count()
for _ = 1, 80 do   -- back up the list: the cursor's walk goes down only
	if page().cursor <= 2 then break end
	press("up") wait(6)
end
log("game data: " .. packs .. " packs, the played one at row " .. tostring(played) .. ", another at " .. tostring(other))
expect(packs >= 3 and played and other, "three packs, one of them the played one")
expect(cursor_to(played), "the cursor reaches the played pack")
confirm() wait(20)
expect(not page().asking, "the played pack asks nothing")
expect(cursor_to(other), "the cursor reaches another pack")
confirm()
expect(wait_until(function(s) return s.page and s.page.asking end, 100), "another pack asks first")
expect(page().sub == 1, "on NO")
confirm() wait(20)
expect(not page().asking and page().name == "game_data", "NO: the page stays")
confirm()
expect(wait_until(function(s) return s.page and s.page.asking end, 100), "asked again")
press("right") wait(6)
if page().sub ~= 2 then press("down") wait(6) end
expect(page().sub == 2, "YES under the cursor")
confirm()
-- YES ends the run where the game would start again on the pack (the log says which); a run that goes on fails the test's read of it
wait(300)
quit()
