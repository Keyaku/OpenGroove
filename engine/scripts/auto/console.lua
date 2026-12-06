-- The debug console's drop-down: the key under Esc (here `) opens it on any screen and freezes the game, the keys type into
-- it, Enter runs the line, ` or Esc closes it and the game runs on (.claude/docs/engine/TESTING.md "The debug console").
--   bust_a_groove --disc <disc> --auto scripts/auto/console.lua (BUST_CONSOLE_SHOTS=<dir>: its pictures)

local function screen_is(name) return function(s) return s.screen == name end end
local ESC, ENTER = string.char(27), string.char(13)
local dir = env("BUST_CONSOLE_SHOTS")   -- a directory: the console's pictures written there

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80) press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(100)
key("`") wait(3)
expect(state().screen == "console", "` opens the console on the main menu (" .. state().screen .. ")")
type("help") wait(1) key(ENTER) wait(3)
if dir then shot(dir .. "/console_menu.png") wait(2) end
key(ESC) wait(3)
expect(state().screen == "menu", "Esc closes it and the menu runs on (" .. state().screen .. ")")
wait(50) press("start")
expect(wait_until(screen_is("select"), 900), "the select")
wait(200) press("start")
expect(wait_until(screen_is("battle"), 1500), "the battle")
wait(300)
key("`") wait(3)
expect(state().screen == "console", "` opens the console in the battle")
local t0 = state().battle.tick
wait(30)
expect(state().battle.tick == t0, "the battle stands while the console is open")
type("state") wait(1) key(ENTER) wait(2)
type("hud off") wait(1) key(ENTER) wait(2)
type("step 4") wait(1) key(ENTER) wait(10)
local t1 = state().battle.tick
log("step 4: tick " .. t0 .. " -> " .. t1)
expect(state().screen == "console" and t1 > t0 and t1 - t0 <= 5, "step runs frames under the open console")
if dir then shot(dir .. "/console_battle.png") wait(2) end
type("hud on") wait(1) key(ENTER) wait(2)
key("`") wait(5)
expect(state().screen == "battle", "` closes it and the battle runs on")
wait(20)
expect(state().battle.tick > t1, "the battle moves again")
-- inside the debug freeze, the console closes back into the freeze
key(string.char(128 + 66)) wait(3)
expect(state().screen == "frozen", "F9 freezes")
key("`") wait(3)
expect(state().screen == "console", "` opens the console in the freeze")
key("`") wait(3)
expect(state().screen == "frozen", "closing it leaves the freeze")
key(string.char(128 + 66)) wait(5)
expect(state().screen == "battle", "F9 resumes")
-- one freeze for both layers: F9's layer under the console, F9 inside the console takes its layer away (closing then
-- resumes), and F9 inside a console opened over the running game brings the layer (closing then leaves the freeze)
local F9 = string.char(128 + 66)
key(F9) wait(3)
if dir then shot(dir .. "/freeze_layer.png") wait(2) end
key("`") wait(3)
expect(state().screen == "console", "the console over F9's freeze")
if dir then shot(dir .. "/console_over_layer.png") wait(2) end
key(F9) wait(3)
expect(state().screen == "console", "F9 in the console keeps it open")
if dir then shot(dir .. "/console_no_layer.png") wait(2) end
key("`") wait(5)
expect(state().screen == "battle", "closing it after F9 resumes")
wait(10)
key("`") wait(3)
key(F9) wait(3)
key("`") wait(3)
expect(state().screen == "frozen", "F9 in a console over the game: closing it leaves F9's freeze")
key(F9) wait(5)
expect(state().screen == "battle", "F9 resumes")
quit()
