# The Tutorial

The port's own mode (not in the original): a guided round that teaches the game by stopping it for lessons. It is reached from practice's dancer select and runs on the battle's own rules. The in-game manual is its companion (`MENUS.md` "The manual").

## The select

- Practice's select (kind 3) has a mode, as the 1P select has Free Play: L1 / R1 switch Practice and Tutorial while the own dancer is picked (`bust_frontend.tutorial`; every way in opens in Practice). The mode's button is the header's first icon, pressable: the effects' chick (kyotu00's page in kyotu10's palette, row 6, the 16 x 16 cell at (0x28, 0x38); `bust_hud_art_fx_page`, `bust_fe_art.icons_fx`), drawn 14 x 14 at the button's middle, whole in the Tutorial and at half brightness (shade 0x40) in Practice. In the Tutorial the button is pressed in: its pill drawn darker in its own shape (`icon_button`'s `pressed`, 5/8 of its shade), the icon a line lower. The second side's curtain opens in the Tutorial as in Free Play.
- **The opponent** is drawn at the own dancer's confirm (`roulette_start`): one of the dancers with a stage of their own (`bust_fe_tutorial_slots`: twelve on the disc), never the own dancer, from the select's seed, its ticks and the cursor.
- **The roulette** (`fp_phase 2`) only shows it: the second side's dancer steps through those dancers in the select's order, without the slide, its portrait at half brightness (0x40) and the list's highlight following, each step later than the last (`roulette_wait`: 2 ticks at first, 10 at the end; 24 to 35 steps, 1.9 to 2.9 s, starting where the last step lands on the opponent). A confirm stops it at once on the opponent drawn, never on the dancer shown. Stopped, the portrait is whole and the select's confirm runs (curtains, exit) to `BUST_FE_START_TUTORIAL`. The pointer, BACK and the costume do nothing meanwhile.
- `tests/test_tutorial.c` `test_roulette` (40 seeds, by itself and stopped).

## The round

`bust_battle_start_tutorial(b, assets, seed, dancer0, dancer1)`: a Free Play round (`free_play` set: no ladder step, no continue) on the human's own stage (`bust_battle_vs_stage(dancer0)`), both dancers loaded, the AI counter 0, no mods. `main.c` `start_tutorial` loads it behind the plain loading page (no announcer) and shows one dancer (`round_actors` 1). `b->tutorial` is the part:

| Part | What runs |
|---|---|
| `BUST_TUT_SOLO` | The human alone. The gate has no turn, no code edge and no stream end, and `beat_countdown` is held at 64 (room for a Freeze): one free section without end. The rules are `bust_turn_human_update` (the gauge and its level, as a battle's), then practice's beat bar (`practice_bar_step`). Both sides' stock is held at 0. The opponent gets no update and no prompts. |
| `BUST_TUT_DUEL` | `bust_battle_tutorial_duel`: the round begun again (`begin_round`) against the opponent, the whole HUD. `tut_free` holds back a turn the stream is in (the same gate mask) until `tut_free_release` lets it end, at the stream's next code edge or at once while the stream is in a free section of its own. In the stream's own free section nothing is masked: the gate and the beats left are the chart's, so the bar before a solo is as in any round (no prompt, no Freeze, no attack). |

State on `bust_battle_state`, set by the director: `tut_level_pin` (SOLO: the gauge held under level 2's threshold), `tut_attack_off[p]` (the side's stock forced to 0 each tick; the HUD shows two still icons in the dimmed row, the human's at shade 0x48), `tut_attack_kept[p]` (held off with a stock it keeps: the count the HUD goes on showing, as it is, and the side's again when its attacks come on; -1 none: the one attack a side before the first solo leaves the rest of its stock in view), `tut_hud` (`BUST_TUT_HUD_BAR | GAUGE | STOCK | ENEMY`: the parts drawn; the prompts always; `bust_battle_hud_part`), `tut_shade[]` (the brightness the gauge and name, the stock and the opponent's side fade in at, `bust_battle_hud_shade`), `tut_banner_off` (no intro banner under a lesson), `tut_gauge_floor` (SOLO: the human's gauge never under it: level 2's threshold from the first Freeze to the second row's lesson), `tut_prompts_show` (both prompt rows drawn whatever the turn handlers would hide: the opponent's lesson, where the opponent's row is the free section's first prompt). `bust_battle_restart` puts a Tutorial round back to SOLO.

**Scripted moves.** `bust_battle_ctx.script_on[p]` / `script_code[p]`: the side's next decision at a confirm is that code (-1: nothing), taken once, in `bust_turn_cpu_update`, `bust_turn_human_update` and `bust_turn_scripted_update`. Everything after the decision is the handlers' own (the steal's resolution, the scoring, the acceptance rules).

**The endless clock.** `bust_beat_set_loop`: `clock.loop` is the song's whole bars (`beats` rounded down to a multiple of 4); beat `loop + k` is `bust_beat_loop_ticks` after beat `k`, and the counter runs on past `beats`. The tick never goes back.

**The song's loop.** `bust_music_set_loop(m, start, end, fade)`: decoding reaches `end` and goes on from `start`, sample exact (the XA decoder's state and sector before the start's sector are kept and taken up again; a PCM song moves its read place), the `fade` seconds before the end crossfaded with those before the start (kept as they first play); the position keeps counting, so the clock that follows it runs on. `main.c` `tutorial_solo` sets it from the first beat's onset for the clock's loop, 0.06 s of crossfade. A song's start or stop ends the loop.

**The camera.** From the first lesson the first part's camera is the Tutorial's (`tutorial_camera`, the director still stepping under `cam_owned`): eye (home x, home y + 0x2f0, 3400), target the same at z 0, GTE h 0x180; once the opponent has come in, eye (0, y, 4000), the director's resting shot. It eases into each place over 0.9 s (a smoothstep on the wall clock, since a lesson stands the round's: eye, target, roll and screen distance from the camera as it was drawn, the director's intro at the first lesson); a headless run takes the place at once. On a marker stage (ROBO's) it is the Tutorial's only in front of the human's giant, which stands at the origin at its full size (`mechanics/Placement.md` "Stage 11": in the Tutorial the human's special dancer is the giant), and the director's from the moment the opponent has come in: its special-stage shots frame the giant with the small dancer on its building. Without a giant the director has it throughout (`main.c` `tutorial_cam`). The second part is the director's.

## The director

`app/tutorial.c`, after every tick of the round (`bust_tutorial_tick`) and once a pass (`bust_tutorial_frame`, the fades and the press). A lesson sets `frozen`: no game frame passes (`battle_frame` runs 0 ticks) and the buttons held when it ends are blocked until released.

**The music under a lesson** (`main.c` `tutorial_hold`; the pass's reset of the audio hold leaves a lesson's alone):

- *First part:* the song plays on, ducked to 70 % (the mixer's DUCK hold). At the press that ends the lesson (`BUST_TUT_EV_RELEASE`, `tutorial_release`) the round waits (`tut_wait`) for the next place in the music a whole number of bars after the one it stood at, at least a beat away: a lesson that stopped on a third beat goes on at a third beat. On the wait's last three beats the continue countdown's digits 3, 2, 1 stand where READY and GO! do (`bust_hud_art_draw_count`). Not before the first beat, where READY and GO! themselves stand (the first lesson's resume has no count). From there the song counts as that many bars earlier (`g_music_shift`, taken off the heard position in `heard_clock` and the catch-up; 0 again at each song's start), so the clock never chases the music. The first part's clock and song both loop on whole bars, so the shift keeps them in step.
- *Second part,* where the chart's place in the song matters (the dodge, the attack, the solos): the mixer's FREEZE hold stands the song and the voices, and the round goes on with them as the page fades out.
- Without a device that plays (a headless run) there is no wait.
- A touch screen's bottom bar is not drawn under a lesson (`g_touch_bar_off`): the page has its own press line, and a tap anywhere is the confirm.

| Step | The lesson comes | Pages |
|---|---|---|
| S_HUD | one bar before the first beat | HUD: the prompt bar, the confirm box, the beat bar |
| S_FIRST | the confirm after the first Freeze (`PF_SPECIAL_DONE` rising); the gauge is set to the middle of level 2, unpinned, and floored at level 2 until the SECOND lesson | FREEZE, then GAUGE (the gauge fades in) |
| S_SECOND | 12 ticks after the second prompt row shows (every 6 confirms without one the gauge goes up a level) | SECOND |
| S_FREE | the confirm after another Freeze, or 24 ticks after a miss once 6 moves were tried | ATTACKS (the stock fades in, off), ENEMY (`BUST_TUT_EV_ENEMY`: the opponent fades out of the dark over half a second, `bust_scene.actor_dark` scaling its light; its side of the HUD fades in and both prompt rows stand), RESET (`BUST_TUT_EV_DUEL`: the second part) |
| D_WAIT | the opponent's attack is scripted for the confirm that ends bar 4, 5 or 6 (by the seed); the lesson on the next fourth beat's onset | DODGE: waits for the dodge button; the dodge is scripted at the press |
| D_DODGED | the opponent's attacks are off again (its one attack is spent) and the human's are on (stock 2); the lesson on the next fourth beat's onset (a bar later while the human is caught or mid Freeze) | ATTACK: waits for the attack button; the attack is scripted, and the opponent's next decision is nothing: caught |
| D_SOLO | 10 ticks into the human's first solo turn; the human's attacks are off from its lesson's attack landing (D_HIT) to here, where both sides' come on for good (stock 2): one attack each before the first solo | SOLO, then FINAL (nothing more to teach) |
| (second part, once each) | the end of a solo of the human's in which every confirm landed a move of the hidden route (chain codes 50..53), two or more | SECRET after a long solo; SECRET_SHORT after a short one (two confirms), where the route scores least |

- A page fades in and out over 15 ticks (`BUST_TUT_FADE`); the press is taken from half way in. The confirm is the menus' (the keyboard's CONFIRM, the confirm button's swap, a click or a tap anywhere: `menus_up` counts a confirm lesson as a menu); the dodge and attack buttons are the round's own bits, read from the dancer's free list (`bust_tutorial_face`: the slot of `BUST_CODE_STEAL` / `BUST_CODE_ATTACK`; square and triangle on the disc).
- The pause does not open over a lesson. The round's end is Free Play's prompt in its two-row form: RESTART TUTORIAL (the first part again) / QUIT (the main menu), `bust_pause_init_tutorial`.

## The lessons' drawing

`app/tutorial_draw.c`: a page is up to three boxes (text wrapped in the small UI font on a subtractive plate), each with a gold frame round the HUD part it explains and a line to it (`target_rect`, from the HUD's own layout keys), a column's boxes stacked by their wrapped height; the HUD page's boxes show the four arrows and the two confirm buttons in the icon set in force. The plate darkens through the fade's first half and the text brightens through its second. The press line at the frame's bottom is not faded: "Press %b to continue / dodge! / attack!!" with the button where `%b` is (the menus' confirm icon, or the round's face button as the prompts draw it), "Tap to continue" on a touch screen. The texts are English in the source, each with an id (`tutorial.hud.moves`, `tutorial.press.dodge`, ...) that the language's sentence file translates it by (`bust_tr_id`, `lang/<letter>_text.txt` `ID=TEXT`). The press line's buttons are drawn in the 2D layer (`bust_fe_named_action`, `bust_hud_face`): the menus' own icon call draws at the menus' depth, which a round's picture covers.

Practice's beat bar is drawn a prompt row lower than in practice (`bust_practice_screen_draw_bar` with `hud.prompt`'s row pitch), where the second prompt row comes up.

## Checks

- `tests/test_tutorial.c`: the roulette; the song's loop on a ramp and on a song of the disc (the frames after the loop are the song's from its first beat, the crossfade has no step); the endless first part; three whole Tutorial rounds on the autoplay (the eleven pages in order, the hidden route's page on the run that dances it and on no other, the gauge's floor, level 2 at the gauge's lesson, the HUD's parts at each, the dodge, the attack landing, the round's end); every language's pages above the press line and translated.
- `scripts/auto/tutorial.lua` through the real loop: the select, the roulette, every lesson with the round standing under it, the second part, RESTART TUTORIAL. The automation's `state().tutorial` (`page`, `frozen`, `need`, `fade`, `part`, `hud`) and `state().select.tutorial` / `.roulette`.
- The console's `battle tutorial [p1 CODE] [p2 CODE]` starts one from any screen.
