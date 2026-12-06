-- The menus on a touch screen (--touch-sim): the title shows no buttons (a tap anywhere starts); the bottom bar is the
-- CONFIRM / BACK of every menu screen, the original's bar-less main menu too, whose rows close up above it, with the help's
-- HELP in its middle; a tap there turns the help on (its text then fills the middle) and off again.
--   bust_a_groove --disc <disc> --touch-sim --auto scripts/auto/touch_menu.lua
local function button(name)
	for _, b in ipairs(state().touch) do if b.name == name then return b end end
end

local function tap(b)
	touch(b.x + b.w // 2, b.y + b.h // 2) wait(2) lift() wait(2)
end

expect(wait_until(function(s) return s.screen == "title" end, 3000), "the title")
wait(120)
expect(#state().touch == 0, "the title shows no touch buttons (" .. #state().touch .. ")")
tap({ x = 250, y = 120, w = 8, h = 8 })
expect(wait_until(function(s) return s.screen == "menu" end, 600), "a tap leaves the title for the main menu")
expect(wait_until(function(s) return s.screen == "menu" and button("help") ~= nil end, 300), "the main menu's bar has HELP")
wait(60)
local bar = button("confirm")
local m = state().menu
expect(bar ~= nil and m ~= nil and m.bottom <= bar.y, "the main menu's last row ends above the bar (" .. (m and m.bottom or -1) .. " vs " .. (bar and bar.y or -1) .. ")")
local h = button("help")
local confirm_mid = h and h.x + h.w // 2 or 256
if h then
	local narrow = h.w
	tap(h)
	wait(5)
	local h2 = button("help")
	expect(h2 ~= nil and h2.w > narrow, "HELP turns the help on: its text takes the bar's middle (" .. narrow .. " -> " .. (h2 and h2.w or -1) .. ")")
	if h2 then tap(h2) wait(5) end
	local h3 = button("help")
	expect(h3 ~= nil and h3.w == narrow, "a tap on the text turns it off")
end
-- a tap on a row that is not offered (DANCE VIEW on a new profile, the row above EXTRA) chooses nothing, the cursor's row neither
if m and state().menu.cursor == 1 then
	wait(300)   -- the menu's intro takes no confirm
	tap({ x = confirm_mid, y = m.bottom - 22 - 26, w = 2, h = 18 })
	expect(not wait_until(function(s) return s.screen ~= "menu" end, 900), "a tap on a locked row does not choose the cursor's")
end
-- a controller's press leaves the bar where it is (touch is the device's main input), on the main menu and on the selects
press("down") wait(20)
expect(button("confirm") ~= nil and button("back") == nil, "the bar stays on the main menu after a controller's press, with no BACK")
for _ = 1, 12 do if state().menu.cursor == 1 then break end press("down") wait(20) end   -- the first press only brings the highlight back
press("start")
expect(wait_until(function(s) return s.screen == "select" end, 900), "the 1P select")
wait(200)
press("down") wait(20)
expect(button("confirm") ~= nil and button("back") ~= nil, "the bar stays on the 1P select after a controller's press")
-- the 1P select's drags: up and down on the list scroll it, sideways on a side swipe that side's dancer (a step each); the
-- places are the 512-wide composition's, centred in the frame, whose width the bar's BACK button gives
local back = button("back")
expect(back ~= nil and button("confirm").x < back.x, "CONFIRM on the left, BACK on the right")
local ox = back and (back.x + back.w + button("confirm").x - 512) // 2 or 0
local function drag(x, y, dx, dy)
	touch(ox + x, y) wait(2)
	for i = 1, 6 do touch(ox + x + dx * i // 6, y + dy * i // 6) wait(1) end
	lift() wait(40)
end
local s0 = state().select
drag(250, 190, 0, -80)
expect(state().select.top > s0.top and state().select.slot == s0.slot, "a drag on the list scrolls it, the cursor stays")
drag(250, 110, 0, 80)
expect(state().select.top == s0.top, "and back")
drag(80, 190, 0, -80) drag(430, 190, 0, -80)
expect(state().select.top == s0.top and state().select.slot == s0.slot, "an upright drag on a side does nothing")
drag(250, 120, 60, 0)
expect(state().select.slot == s0.slot, "nor a sideways one on the list")
drag(130, 120, -60, 0)
expect(state().select.slot == s0.slot + 1, "a swipe to the left on player 1's side: the next dancer down the list")
drag(70, 120, 60, 0)
expect(state().select.slot == s0.slot, "to the right: back up")
drag(450, 120, -60, 0)
expect(state().select.slot == s0.slot and state().select.opponent == -1, "nothing on the second side in Story Mode")
press("l1") wait(60) press("cross") wait(60)
local f0 = state().select
expect(f0.opponent >= 0, "Free Play's opponent pick")
drag(390, 120, 60, 0)
expect(state().select.opponent == f0.opponent + 1 and state().select.slot == f0.slot, "a swipe to the right on the second side, mirrored: the opponent's next")
drag(450, 120, -60, 0)
expect(state().select.opponent == f0.opponent, "to the left: back")
drag(130, 120, -60, 0)
expect(state().select.slot == f0.slot + 1, "on the left still player 1's")
press("circle") wait(60)
tap(button("back") or { x = 0, y = 0, w = 2, h = 2 })
expect(wait_until(function(s) return s.screen == "menu" end, 900), "the bar's BACK leaves the select")
wait(260)
local l, r = button("confirm"), button("back")
expect(l ~= nil and r == nil, "the main menu's bar: CONFIRM, no BACK")
log("touch_menu: done, menu bottom " .. (m and m.bottom or -1) .. ", bar top " .. (bar and bar.y or -1))
