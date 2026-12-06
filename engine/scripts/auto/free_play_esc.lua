-- Free Play and Esc: R1 on the 1P select, two confirms (own dancer, then the opponent), the battle; Esc pauses it, and Esc on
-- the pause leaves it up (the pause is the round's prompt already: .claude/docs/engine/MENUS.md "Esc and the prompts"); RETRY; the
-- round's end shows the Free Play prompt, whose EXIT STAGE goes back to the select; in a second round the pause's QUIT
-- goes back to the select too, still in Free Play (the first confirm picks the own dancer and stays).
--   bust_a_groove --disc <disc> --auto scripts/auto/free_play_esc.lua

local function screen_is(name) return function(s) return s.screen == name end end
local ESC = string.char(27)

expect(wait_until(screen_is("title"), 3000), "the title")
wait(80)
key(ESC)
expect(wait_until(screen_is("quit"), 10), "Esc on the title asks")
press("start")                          -- NO
expect(wait_until(screen_is("title"), 10), "NO goes back to the title")
press("start")
expect(wait_until(screen_is("menu"), 600), "the menu")
wait(200)
press("start")                          -- the 1P game
expect(wait_until(screen_is("select"), 900), "the dancer select")
wait(200)
press("r1")
wait(2)
press("start")                          -- the own dancer: the sound only
wait(10)
expect(state().screen == "select", "still the select after the first confirm")
press("down")
wait(2)
press("start")                          -- the opponent
expect(wait_until(screen_is("battle"), 1500), "the Free Play battle")
wait(100)
key(ESC)
expect(wait_until(screen_is("pause"), 10), "Esc pauses")
wait(40)
key(ESC)
wait(10)
expect(state().screen == "pause", "Esc on the pause leaves it up (" .. state().screen .. ")")
press("start")                          -- RETRY
expect(wait_until(screen_is("battle"), 10), "RETRY")
expect(state().battle.free_play, "a Free Play battle")
expect(wait_until(screen_is("free_prompt"), 12000), "the round's end shows the prompt")
wait(10)
press("down")
wait(2)
press("start")                          -- EXIT STAGE
expect(wait_until(screen_is("select"), 60), "EXIT STAGE goes back to the select")
wait(300)
press("start")                          -- the own dancer (in Free Play: the select stays for the opponent's pick)
wait(10)
expect(state().screen == "select", "the select after EXIT STAGE is in Free Play (" .. state().screen .. ")")
press("down")
wait(2)
press("start")
expect(wait_until(screen_is("battle"), 1500), "a second battle")
expect(state().battle.free_play, "the second battle is Free Play")
wait(100)
key(ESC)
expect(wait_until(screen_is("pause"), 10), "Esc pauses the second round")
wait(40)
press("down")
wait(2)
press("start")                          -- QUIT
expect(wait_until(screen_is("select"), 120), "the pause's QUIT in Free Play goes back to the select (" .. state().screen .. ")")
wait(300)
press("start")
wait(10)
expect(state().screen == "select", "that select is in Free Play (" .. state().screen .. ")")
press("down")
wait(2)
press("start")
expect(wait_until(screen_is("battle"), 1500), "a third battle")
expect(state().battle.free_play, "the third battle is Free Play")
quit()
