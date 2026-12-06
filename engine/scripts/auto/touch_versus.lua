-- The versus select on a touch screen with no second player (--touch-sim): while player 1 picks the stage a tap on a name
-- goes to its dancer's stage and a swipe on the picture to the next or the one before, a tap on EXIT is player 1's BACK, and EXIT held leaves to the main menu.
--   bust_a_groove --disc <disc> --touch-sim --auto scripts/auto/touch_versus.lua
local function button(name)
	for _, b in ipairs(state().touch) do if b.name == name then return b end end
end

local function tap(x, y)
	touch(x, y) wait(2) lift() wait(30)
end

local function mid(b) return b.x + b.w // 2, b.y + b.h // 2 end

expect(wait_until(function(s) return s.screen == "title" end, 3000), "the title")
wait(120)
tap(250, 120)
expect(wait_until(function(s) return s.screen == "menu" end, 600), "the main menu")
wait(300)
local help, confirm = button("help"), button("confirm")
expect(help ~= nil and confirm ~= nil and button("back") == nil, "the main menu's bar has no BACK")
local menu_help_x = help and help.x or -1
for _ = 1, 12 do if state().menu.cursor == 2 then break end press("down") wait(20) end
press("cross")
expect(wait_until(function(s) return s.versus ~= nil end, 900), "the versus select")
wait(300)
local exit = button("back")
expect(exit ~= nil, "its bar has EXIT")
local ox = (exit.x + exit.w + button("confirm").x - 512) // 2   -- the 512-wide composition's place in the frame
tap(ox + 89, 143 + 13)
expect(state().versus.phase == 0 and state().versus.stage == 0, "no dancer chosen yet: a name does nothing")
tap(mid(exit))
expect(state().versus.tag, "a tap on EXIT puts player 1's tag up")
tap(mid(exit))
expect(not state().versus.tag, "and a second takes it down")
press("cross") wait(60)
expect(state().versus.phase == 1, "player 1 locks and picks the stage")
for i = 0, 9 do
	tap(ox + (i < 5 and 89 or 422), 143 + 13 * (i % 5))
	expect(state().versus.stage == i, "a tap on name " .. i .. ": its stage (" .. state().versus.stage .. ")")
end
tap(ox + 89, 143)
local s0 = state().versus.stage
tap(ox + 290, 170)
expect(state().versus.stage == s0 and state().versus.phase == 1, "a tap on the picture does nothing")
local function swipe(dx)
	touch(ox + 256, 170) wait(2)
	for i = 1, 6 do touch(ox + 256 + dx * i // 6, 170) wait(1) end
	lift() wait(40)
end
swipe(-60)
expect(state().versus.stage == s0 + 1, "a swipe to the left: the next stage, one a swipe (" .. state().versus.stage .. ")")
swipe(60)
expect(state().versus.stage == s0, "to the right: back")
press("cross") wait(60)
expect(state().versus.phase == 2, "player 1 is ready, nobody is there to lock player 2")
tap(ox + 89, 143 + 26)
swipe(-60)
expect(state().versus.stage == s0, "ready: a name and a swipe change nothing")
touch(mid(exit))
expect(wait_until(function(s) return s.versus and s.versus.hold > 40 end, 600), "EXIT held: the hold runs")
lift() wait(30)
expect(state().versus ~= nil and state().versus.hold == 0 and state().versus.phase == 2, "let go early: nothing, not a tap either")
touch(mid(exit))
wait_until(function(s) return s.versus and s.versus.hold > 60 end, 600)
expect(wait_until(function(s) return s.screen == "menu" end, 1500), "held whole: the main menu")
lift() wait(300)
expect(state().screen == "menu", "the finger up there chooses nothing")
help = button("help")
expect(help ~= nil and help.x == menu_help_x, "the main menu's HELP stands where it did")
for _ = 1, 12 do if state().menu.cursor == 4 then break end press("down") wait(20) end
press("cross") wait(60)
local sub = button("help")
expect(button("back") ~= nil and sub ~= nil and sub.x == menu_help_x, "as on OPTIONS, whose bar has BACK (" .. (sub and sub.x or -1) .. ")")
log("touch_versus: done, HELP at " .. menu_help_x)
