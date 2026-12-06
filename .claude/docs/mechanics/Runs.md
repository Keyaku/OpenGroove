# A run: the dancer ids, costume B, the difficulty, the clear record

How mode 13 (the one-human-against-the-computer ladder) loads each round, which costume the loader is asked for, where the difficulty and the clear/unlock record live, and what happens at the end of a round and of a run. Sources: `decomp/b_8001be08_modes.c` (`mode13_init`, `chart_move_build` `0x8001f5b4`, `mode13_exit` `0x8001f8b4`, `mode_record_clear` `0x800212ac`), `decomp/d_80029fb0_card.c` (the payload), `decomp/f_8003586c_loader.c` (the selector bytes), the EXE's name tables read back by `engine/tests/test_roster.c`, and the frozen battle RAM.

## The dancer id

One number serves as the dancer, the stage, the song and the opponent: `moveset_index[p]` (`0x80068770`), the ladder's entry `0x80054ce8[row*12 + cursor]`, `stage_id` (`0x80068752`), the music channel and the low nibble of the loader's selector byte. Its order is the order of every EXE name table:

| id | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| code | HEAT | STRI | FRIE | HAM | KERY | SYOW | PINK | KITY | HIRO | GAS | KAPO | ROBO | PET | SHOP |

Tables (all read back from the EXE; each is `char *[...]` indexed `lang * 56 + (sel >> 4) * 28 + (sel & 15)` for the language trees, `(sel >> 4) * 28 + (sel & 15)` for the rest; language 0 is the English tree):

| table | content |
|---|---|
| `0x80059510` | `PLAYER1E/P_<code>A1.DFS` (variant 0), `PLAYER3E/P_<code>A3.DFS` (variant 1): player 0's textures |
| `0x80059548` | `PLAYER1E/P_<code>B1.DFS`, `PLAYER3E/P_<code>B3.DFS`: player 1's textures |
| `0x80059970` | `PLAYER2/P_<code>A2.DFS`, `PLAYER4/P_<code>A4.DFS`: player 0's mesh and animation |
| `0x800599a8` | `PLAYER2/P_<code>B2.DFS`, `PLAYER4/P_<code>B4.DFS`: player 1's mesh and animation |
| `0x80059a50` | `STAGEE/ST_<code>.DFS`, 12 per language, indexed by the stage id (ids 12 and 13 have no stage) |

Three-letter codes are padded on disc (`P_HAM_A1`, `P_GAS_A1`, `P_PET_A1`). The stage id is the index into the stage table, not its reverse (`Timing.md` "How the table is built"). The frozen battle RAM is FRIE against FRIE: `moveset_index = 2, 2`, `stage_id = 2`, loader stage byte `0x80097a78 = 2`, selector bytes `0x80097a84/85 = 0x02, 0x12`.

## Costume B

`chart_move_build` (and `mode18_setup`) build the loader's selector bytes: `selector[p] = moveset_index[p] + (alt_costume[p] == 1 ? 0x10 : 0)`, stored at `0x80097a84` (player 0) and `0x80097a85` (player 1), with `loader_stage_id = stage_id` at `0x80097a78`. The loader splits it: `dancer = sel & 15`, `variant = sel >> 4`. Variant 1 selects the `PLAYER3E` texture file and the `PLAYER4` mesh/animation file; side picks the A or B column (player 0 the `A` files, player 1 the `B` files, in both variants).

`alt_costume` (`0x80068754/55`) is set in `chart_move_build` right after the opponent is picked: `mine = moveset_index[p]; if (mine == 12) mine = 5; alt_costume[o] = mine == opponent ? (alt_costume[p] + 1) & 1 : 0`. The player's own flag is never set by mode 13. RAM: `0x80068754/55 = 0, 1`; selectors `0x02, 0x12`. The `...B1/B2` files of the A variant are not costume B: they are player 1's copy of the same dancer. Verified by `engine/tests/test_roster.c` (112 names against the EXE) and `engine/tests/test_run.c` (a mirror round loads the opponent from `PLAYER4/` and `PLAYER3E/`).

Engine: the run's first opponent is picked before the select's costume reaches the ladder, so `bust_battle_set_human_costume` sets the human's flag and applies the mirror rule again to the opponent already picked (`test_run`), so that with costume B the first round's mirror opponent wears B too.

## The stage order and the difficulty curve

The order is one of four fixed ladders, not a per-stage weighting. `mode13_init` (`0x8001f15c`) draws `row = rand() % 4` into `chart_row` (`0x80068750`) once per run and clears `chart_cursor` (`0x80068763`) (the engine's `bust_ladder_init`), and stage `n` (1-based) of the run is `0x80054ce8[row * 12 + n - 1]` (`chart_move_build` `0x8001f5b4`: `stage_id = chart_rows[chart_cursor + chart_row * 12]`). The four rows, read from the EXE:

| row | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | HEAT | FRIE | KERY | HIRO | PINK | KAPO | HAM | KITY | GAS | SYOW | STRI | ROBO |
| 1 | FRIE | HAM | PINK | GAS | KITY | KAPO | SYOW | HIRO | KERY | HEAT | STRI | ROBO |
| 2 | GAS | KERY | SYOW | PINK | KITY | KAPO | HIRO | HAM | HEAT | STRI | FRIE | ROBO |
| 3 | HIRO | KERY | GAS | PINK | KITY | KAPO | HEAT | SYOW | STRI | FRIE | HAM | ROBO |

Each opponent sits at one of (at most) four stage numbers, each with probability 1/4: HEAT 1 / 10 / 9 / 7, STRI 11 / 11 / 10 / 9, FRIE 2 / 1 / 11 / 10, HAM 7 / 2 / 8 / 11, KERY 3 / 9 / 2 / 2, SYOW 10 / 7 / 3 / 8, PINK 5 / 3 / 4 / 4, KITY 8 / 5 / 5 / 5, HIRO 4 / 8 / 7 / 1, GAS 9 / 4 / 1 / 3, KAPO always 6, ROBO always 12. The human's own dancer is not removed: a mirror match loads the opponent in costume B (above). KAPO is 6th in every row, HEAT 1st in one of four.

The difficulty is one byte, the AI counter `0x80068751`, carried across the run:

- `mode13_init` seeds it by the difficulty (0 / `0x14` / `0x32`).
- Each won round, `mode13_exit` (`0x8001f8b4`) steps the stage number (`chart_cursor`) and adds `score / 15000` (the winner's score, integer division) and a fixed nudge by the new stage number: +5 entering stage 3, -4 entering 4, +7 entering 5, -5 entering 6, +7 entering 12 (cumulative at stage 1..12: 0, 0, 5, 1, 8, 3, 3, 3, 3, 3, 3, 10).
- Within a round `ai_decide_move` adds 1 each time it declines a pending steal (`AI.md`).
- `mode13_run` clamps it every frame by the difficulty: EASY at most `0x28`, NORMAL `0x14..0x46`, HARD `0x32..99`. A lost round with the retry bit resets it (and `ai_level_saved`) to 0, then the clamp lifts it back to the difficulty's floor.

The counter is the whole curve: it sets the CPU's combo cap (`counter / 10 + 1`), its attack logic (segments at `0x1e`, `0x32`, `0x50`) and the steal odds (`AI.md`). Besides the ladder itself, only the `STAGE n` banner (`hud_round_banner` `0x80027adc`) and the loading page's round label (`loading_screen_step` `0x8003b640`) read the stage number; nothing in the battle does. So most of the climb is the player's own score (about +1 per 15000 points a round); the fixed nudges add at most 10.

Free Play has no run, so the original leaves the counter at the difficulty's seed whoever the opponent is.

Engine:

- The CPU CURVE option (OPTIONS > GAME) derives a level from the four rows (`game/ladder.c` `bust_ladder_story_level`, `.claude/docs/engine/`).
- The STAGE ORDER option (OPTIONS > GAME) can order Story's stages by their mean place in the four rows (`bust_ladder_weighted_order`, `engine/scripts/data/story_order.bdat`); ORIGINAL draws one of the four rows.
- WEIGHTED: the order is over the dancers of the content's rows (`data/ladder.bdat` when a mod gives one, custom dancers included), the 11 lowest keys then row 0's last, so a run is at most 12 rounds; `story_order.bdat` `[place: dancer place]` names dancers by code.
- Custom stages (the new slots of `custom_stages.lua`, `CONTENT.md` "Custom stages") play in Story under WEIGHTED only, ORIGINAL keeping the original's rows. `bust_ladder_weighted_venues` draws as many venues as rounds but the last, without replacement, from the rounds' own stages (weight 1 each) and the custom stages (`custom_weight` each, default 3). Each custom stage drawn takes its home dancer's round (its base's dancer) when that is free, else a random free round but the last, and the round's opponent stays the run's. With 3 slots at weight 3 a run shows 2.9 of them on average, at weight 1 2.4 (`tests/test_ladder.c`); the round plays the slot's mesh, chart and music, its disc data the base's (`tests/test_custom_stage.c`). The draw is the port's own rand, so the battle's draws stay the original's.

## Difficulty

`0x80068762` (s8): 0 easy, 1 normal, 2 hard (the option screen's `EASY` / `NORMAL` / `HARD`, English table indices 203 / 208 / 213, `Options.md`). `mode13_init` seeds the AI counter `0x80068751` with 0 / `0x14` / `0x32` and `mode13_run` clamps it every frame to `<= 0x28` / `0x14..0x46` / `0x32..99`. The card dialogs persist it: the save writes `PAYLOAD_U8(0x28) = DIFFICULTY` and the load restores `DIFFICULTY = PAYLOAD_U8(0x28)` (`d_80029fb0_card.c`, `card_save_ui` and `card_load_ui`), so it is per card, i.e. per save. The RAM holds 2 at `0x80068762`. Before any load `mode0_boot` (`0x8001dcc0`) sets it to 1 (NORMAL, store at `0x8001dd18`); the engine defaults to 1.

## The clear / unlock record

The save's 256-byte payload is the game's RAM at `0x80051c04`; only the first `0x2a` bytes are copied to and from the card (two copies and the XOR checksum, `Options.md` "The save system"). Layout:

| offset | RAM | field | writer |
|---|---|---|---|
| `+0x00` | `0x80051c04` | the signature `BUST_A_GROOVE` (13 bytes, NUL-padded to `+0x10`) | |
| `+0x10` | `0x80051c14` | `clear_flag_a` | `mode_record_clear` |
| `+0x11` | `0x80051c15` | `clear_flag_b` | `mode_record_clear` |
| `+0x12` | `0x80051c16` | `unlock_char5` | `mode_record_clear` |
| `+0x13` | `0x80051c17` | `unlock_char3` | `mode_record_clear` |
| `+0x14..+0x21` | `0x80051c18` | `char_cleared[14]` | `mode_record_clear` |
| `+0x22` | `0x80051c26` | alternate-song flag `0x800615d4` (u8) | card load/save |
| `+0x23` | | mono flag `0x800615cc` (u8) | card load/save |
| `+0x24` | | CD volume `0x80097a9a` (u8; saved as a u16, read back as its low byte) | card load/save |
| `+0x26` | | `master_scale` `0x80077658` (u16) | card load/save |
| `+0x28` | | difficulty `0x80068762` (u8) | card load/save |
| `+0x29` | | `hud_prompts_on` `0x80068768` (u8; a u32 in RAM) | card load/save |

The live battle RAM's record reads `a = b = 1`, so the u16 at `+0x10` is `0x0101`; `unlock = 0, 0`; `char_cleared` = dancers 0 and 2 only. The record holds the clear/unlock state and the settings; it holds no high scores. Offsets `+0x10..+0x21` are written by `mode_record_clear`, `+0x22..+0x29` by the card dialogs (`d_80029fb0_card.c`).

`mode_record_clear`: `char_cleared[moveset_index[active]] = 1`; if `a == 1 && b == 1` then dancer 5 sets `unlock_char5` and dancer 3 sets `unlock_char3`; else if `difficulty > 0` the first call sets `a`, the next `b`. It is called only at cursor 12. `all_chars_cleared` (`0x80021350`) is 1 when all 14 bytes are 1.

The EXE reads `clear_flag_a` / `clear_flag_b` only in `mode_record_clear` (`0x800212dc`, `0x8002131c`, `0x80021334`) and `char_cleared` only in `all_chars_cleared` (`0x80051c18..25`); the unlock flags `0x80051c16..17` have no reader besides the card copy, so what they unlock is inferred from the writer: PET is unlocked by finishing SYOW's run and SHOP by HAM's, once both clear flags are set (the clears on difficulty > 0 set `clear_a` / `clear_b` first, which open select slots 10 / 11). The flags pair with the secret dancers 12 and 13 (the versus init maps their stage to 5 and 3; `engine/src/game/records.c` `bust_records_dancer_unlocked`: 12 needs `unlock_char5`, 13 needs `unlock_char3`). The writer sets `clear_a` on the first clear above EASY and `clear_b` on the next; it does not test HARD itself (inferred from the writer: two NORMAL clears would do), and sets `unlock_char5` / `unlock_char3` on a clear by SYOW / HAM once both are set, at any difficulty.

PET and SHOP as opponents: the 1P ladder never offers them. Its four rows (`0x80054ce8`, row `rand() % 4`) hold the ids 0..11 only, and ids 12 / 13 have no stage file (writing 12 into the ladder hangs the loader). They are opponents in the versus select (and the port's Free Play) once unlocked, and players everywhere; in mode 13 PET (12) counts as SYOW (5) for the mirror costume (`chart_move_build`, `0x8001f654..0x8001f660`); SHOP (13) is not remapped, so it never draws a mirror costume. In versus the stage of 12 / 13 becomes 5 / 3 (`0x8002142c..0x80021460`).

## The level skip: hold L2, press Select

`mode13_skip_check` (`0x80021390`) runs every frame of mode 13's play substates (`mode13_run`, after the turn handlers, before `pause_check`). When the active player's pad record (`0x800687e8 + 8 * active_player`) has bit `0x1` in its held word (`+0`) and bit `0x100` in its newly-pressed word (`+2`), and `all_chars_cleared()`, it sets `mode_stage` (`0x800674f4`) to 2 and `PF_AHEAD` (`0x200`) in the active player's PlayerState flags: `mode13_exit` then takes the round as won (the ladder's cursor steps on; at cursor 12 the run is cleared). The EXE requires every dancer's byte, all 14, to be set. The skip does not exist in versus (mode 17) or practice.

The pad words are the PS1's in the byte-swapped order the engine's `BUST_PSX_*` use: the low byte L2 `0x1`, R2 `0x2`, L1 `0x4`, R1 `0x8`, Triangle `0x10`, Circle `0x20`, Cross `0x40`, Square `0x80`, the high byte Select `0x100`, Start `0x800`, Up `0x1000`, Right `0x2000`, Down `0x4000`, Left `0x8000`. Engine: `app/battle.c` `level_skip`, `engine/tests/test_mods.c`.

## The end of a round and of a run

`mode13_exit` (stage 2), `PF_AHEAD` in the active player's flags:

- Not ahead: if `beat_gate & 0x800` (the countdown's Start, state `0x15`, `0x800207c4..0x800207dc`) `ai_level = ai_level_saved = 0` and `battle_scene_reset` restarts the round without loading; otherwise tear down, `scene_exit_kind = 5`, `scene_exit_arg = 5`, `mode_index = 0x1f`: mode 31 {5, ADVER}, the title (the continue countdown and the GAME OVER tail run before, in the battle's end states; there is no game-over scene of its own).
- Ahead: `chart_cursor++`, `ai_level += score / 15000` plus the cursor's nudge (cursor 2 +5, 3 -4, 4 and 11 +7, 5 -5); below 12 the same mode loads the next opponent (stage 0 again); at 12: `mode_record_clear`, `scene_exit_kind = 0x1b` (the ending), `scene_exit_arg = 5`, `mode_index = 0x1f`.

Per-round state is rebuilt by `chart_move_build` step 0 (`ai_level_saved = ai_level`, a retry restores it) and `beat_table_build` (`0x800253d0`): beat table, `beat_counter = 0`, `beat_threshold = 4`, `score_tier = 0`, `beat_gate = 0`, `reaction_pending = 0xffff`, both players' score, gauge and `PlayerState` cleared (`+0xe` set to 2, `+2` and `+0xc` kept; `0x800256c0..0x800256dc`); `rand()` is not reseeded.

Engine: `engine/src/app/run.[ch]` (the run above the battle), `game/records.[ch]` (the record), `game/roster.[ch]` (the ids and file names), `app/slots.c` (the save block); a run ends at once as the original: lost to the title, cleared to the ending movie and the credits.

## The continue countdown

`dancer_state_machine` states `0x14..0x16` (`decomp/b_8001be08_dancer.c`; the control flow is read from the disassembly, the role is inferred). When the turn dancer's reaction clip ends and it is not `PF_AHEAD` (a tie counts: the flag goes to the other player), the machine goes `DS_REACT_PLAY` -> `0x14`: `mode_step = 499`. State `0x15` runs one step a game frame (every second vblank, `Enthusiasm.md` "Gate bit `0x800`"): it draws `mode_step / 50` through `hud_countdown` (`0x80027474`: a label sprite at y `0x6c`, the digit at y `0x8a`), then decrements, plays sfx `0xe` when `mode_step % 50 == 0`, calls `0x80026bdc(p)` when `(mode_step - 0x19) % 100 == 0`, takes 50 steps off on pad-edge bit `0x0040` (`PADE_SKIP`), and on `0x0800` (`PADE_QUIT`) sets `mode_stage = 2` and `beat_gate |= 0x800`. At `mode_step < 0` it sets 100 and goes to `0x16`, which counts the 100 steps down and leaves with `mode_stage = 2`. A player who is ahead holds 60 game frames (120 ticks) in `DS_REACT_HOLD` (state 3 counts `mode_step` to `0x3c` once per call, `0x8002015c..0x80020184`), then `mode_stage = 2`.

Start (`PADE_QUIT`, `beat_gate |= 0x800`) is the retry, not a quit (`mode13_exit` `0x8001f8b4`): with the human not ahead and the bit set, the exit sets `ai_level = ai_level_saved = 0` and calls `0x8003a07c` (restart the round on the same opponent, cursor unchanged); the pause menu's retry (`c_80022958_turn.c:868`, store at `0x80026048`) sets the same bit; the countdown running out (no bit) takes the `scene_exit_kind = 5` path (GAME OVER). `PADE_SKIP` (`0x40`) is Cross and `PADE_QUIT` (`0x800`) Start (the pad word is `~((byte2 << 8) | byte3)`, `pad_sample` `0x80029fd0-0x8002a028`, `Enthusiasm.md`).

The retry loads nothing and shows no page (disasm `0x8001f6e0..0x8001f724`): `0x8003a07c` resets both dancers' structs in place, and `chart_move_build`'s setup (mode 14 stage 0, `0x8001f5b4`) after its step 0 tests `beat_gate & 0x800`: set, it clears the bit and moves `mode_substate` (`0x800674f8`) by 3, past substates 1 and 2 (both call `loading_screen_step` `0x8003af7c`: the loading page and its announcer) to 3, the round's start; clear, by 1.

Engine: the decided round's 2 s linger (the port's, `main.c` `step_run`) is skipped for a retry and the round restarts over what is loaded (`restart_round`, as the pause's RETRY); a trace shows the round's tick 0 on the pass after Start. `bust_battle_state.cd_*`, `engine/tests/test_battle.c`.

## The bonus finale

States `0xa..0xf` of `dancer_state_machine` (`decomp/b_8001be08_dancer.c`; the control flow is read from the disassembly, the role is inferred). Entered when the turn dancer's reaction clip ends with `score > 49999`, `level >= 6` and `PF_AHEAD`; the music is halted (`0x8003ca3c`) first.

| State | Does |
|---|---|
| `0xa` | wait for `xa_channel == -1` (the halted music), then `0x80026868(0x32, 0x14)` |
| `0xb` | `cd_volume = saved * 0x9b / 0x7f`, `CdMix`, open channel `0xe`, store the current CD position (`0x80097ac4` to `0x800684a8`) |
| `0xc` | when the CD position passes the opening one: `music_clock = 0` |
| `0xd` | at `music_clock >= 0x5d`: cheer clip `0xa0 + rand % 2` with blend cap `0x1000` (a3) and duration `0x2e9` ticks (the fifth argument, `sw v0, 0x10(sp)`; disassembly at `0x80020420..0x80020428`; not the blend cap), the other player parked |
| `0xe` | cheer clip runs; at its end `xa_music_fade_start(0x50)` and `0x800267ec(0x50, 0x55, 7)`; the skip bit ends the mode |
| `0xf` | idle until the song ends (`xa_channel == -1`) or the skip bit, then the round is over |

Further facts:

- The other player is parked in `DS_DONE` (100, no handler) at the cheer's start.
- `music_clock` restarts at 0 in `DS_FINALE_SYNC` and the camera director reads that clock in the finale (so the solo timeline of gate bit `0x200` starts).
- `DS_FINALE_IDLE` gives the dancer no new clip, so the cheer's last pose holds. The result clips hold too: their headers set `hold_at_end` (+5, `decomp/e_8002f628_dancer_anim.c` "clip header"; FRIE, HEAT: clips 71, 73, 75, 77..83; KAPO also 63; the win clip 77 and the lose clip 81 among them), and nothing commands the dancers between the result clip's end and the finale, so the win / lose pose stays.
- The WINS / LOSE banners are not drawn in the finale (only `hud_banner_flash`), and the HUD is gone with the stream's end (`FrontEnd.md` "When the HUD is drawn").

Engine: `bust_battle_state.fin_*`, `engine/tests/test_battle.c`.

`--battle --stage` in the run (engine): the forced stage's round takes its own place in the run's row (`bust_ladder_seek`: the cursor at the opponent's first column, the counter a run brings there from the difficulty's seed with each earlier round won with 45000 points, as Free Play's curve), so ROBO's round is the run's last and a win ends the run; a stage the row lacks stays the first round.
