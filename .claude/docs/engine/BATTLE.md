# The battle

The rules layer, on the original's model. The specification is the reconstructed C in `decomp/` (`b_8001be08_{modes,turn,dancer,beat}.c`, `c_80022958_{turn,moves}.c`, `d_80029fb0_pad.c`) and its notes in `.claude/docs/decomp/` and `.claude/docs/mechanics/` (`Scoring.md`, `Enthusiasm.md`, `AI.md`, `Runs.md`, `Timing.md`, `Cues.md`); the move-record addressing below is checked against the disassembly. The implementation is `src/game/` (pure logic) and `src/app/battle.c` (the loop).

## A run and a round

A **run** is a ladder of 12 opponents: `0x80054ce8[row*12 + cursor]` (7 rows x 12 bytes; rows 0-3 are each a shuffle of ids 0-10 followed by 11) is the next opponent's id, which is also the stage and the song. The row is `rand() mod 4`, drawn when the run starts; the cursor starts at 0 and steps when the human's `PF_AHEAD` flag is set at the end of a round; at cursor 12 the run is cleared. A **round** is one song against one opponent.

At the end of the song both dancers play a final clip; when it finishes the scores are compared: the player with more points is flagged ahead, on a tie the flag goes to the player after the active one (the computer). If the human is ahead the cursor steps; otherwise the run ends. Playing as the same dancer as the opponent makes the opponent wear costume B (the `PLAYER3E` / `PLAYER4` files); the secret dancer 12 counts as dancer 5. Clearing a run marks the dancer in the clear record and, on normal or hard, advances the two clear flags; with both set, clearing as dancer 5 or 3 sets the two unlock flags (`.claude/docs/mechanics/Runs.md`). The difficulty (easy / normal / hard) seeds and windows the AI counter and is saved with the slot.

### Turns

The stage's stream is a list of `(hi << 8) | k`: `hi` is whose turn (1 = player 1 acts, 2 = player 2, 0 = a **free section**), `k` the beats the code lasts. After the last code the rest of the song is free. The beat clock and the stream drive the round. The confirm pulse (every 4th beat, 5 ticks after its onset) is when anything is decided.

### Input and moves

The pad is sampled every tick into a ring of 150 samples per player, in the PS1 pad layout. On the confirm pulse the matcher looks at the newest fresh face-button press within the last 10 samples and searches the dancer's move lists for a step sequence that occurs, in order, in the last `pad_match_param` samples (`(t[4]-t[3])/2 + (t[3]-t[0])` ticks, as in `battle_prep`). The lists are the free lists (`0x80056cf4[moveset]`, all pointing at `0x80055f54`: plain moves, attack, steal) in a free section and the dancer's turn lists (`0x80056d2c[moveset]`: the 12 chain moves) on the player's own turn; nothing is read on the opponent's turn. A step is a d-pad nibble (compared for equality) or a face nibble; a head record of three presses of one button is a decoy that yields "no move". The prompts on screen are the moves the dancer can play, not a script.

- Plain codes `1..28` sit in rows of 1, 2, ... 7 (row `n` holds `T(n-1)+1 .. T(n)`); `29..35` are the specials. The first move of row `n` needs enthusiasm level `n-1`. A code is accepted when it equals the previous move's row index or the one after; a special must continue a chain and is refused with fewer than 5 beats left.
- Chain codes `50..53`, `60..63`, `70..73` are the dancer's own moves. A chain starts at `t0` and continues with the next code only.
- `110..119` is the attack (needs stock), `170` the steal.

### Scoring

Two handlers score the code into `score_word[p]` (`0x80068798`) and the gauge word (`0x80068790`): `score_active_turn` (own turn, chain codes `50..73`) and `score_move_result` (every other case: plain codes `1..35`, attack `110..119`, steal `170`). With `c = max(combo, 1)` and the move's record `{enth, score}`:

```
score += score * c
gauge += enth * 256 * (1 + c / 2)
```

Records come from the dancer's move set (chain codes) or the move table `0x80056754` (plain codes). The gauge is 8.8 fixed point and sets the level 0-6 from the thresholds `0, 2560, 5120, 8960, 12800, 20480, 25600`. A combo of 3 or more plays an expression, 7 the heat effect. Gaining past the opponent's score raises the overtake cue.

**Missing.** On the confirm pulse a player on turn who produced no code loses a fifth of the gauge when a move was armed (a press was found) and 0x300 otherwise; the combo and the chain are reset. A human who armed a miss has a 1 in 3 chance of the "More rhythm!" cue.

**Attacks.** An attack code queues the attack; at the next pulse it lands on the other player as steal-pending, and the stolen gauge moves 4/5 from the victim to the attacker. The pulse's order is promote, human update, CPU update, transfer.

### The computer

The CPU has one byte, the aggression counter `0x80068751`: seeded by difficulty (0, 0x14, 0x32), clamped every frame to a window (<= 0x28; 0x14-0x46; 0x32-99), and raised at the end of a won round by `score / 15000` plus a nudge by the cursor (cursor 2: +5, 3: -4, 4 and 11: +7, 5: -5). The counter picks a segment (<0x1e, <0x32, <0x50, else) for its free-section decisions (`ai_decide_move`: steal, attack, build a chain by how far the score is ahead of the counter) and decides an own-turn continuation (`ai_continue_move`: chain 50, 60 or 70, or stop with probability 1 in 20 under 0x33).

## Modules (`src/game/`, all pure logic)

| module | role | original |
|---|---|---|
| `exe.c` | the EXE image from the disc (`SCES_013.13`), `vaddr -> file offset`, `rd8/16/32` accessors | the data segment |
| `tables.c` | `bust_data`: every rule table, parsed once from the image | static data |
| `matcher.c` | pad history ring, `bust_match_sequence`, `bust_matcher_find` | `0x8002a060`, `0x8002a20c`, `0x8002a118` |
| `scoring.c` | `bust_player_state`, `bust_battle_ctx`, `player_reset`, level refresh, both handlers, attack promotion, steal transfer, the move-id helpers | `0x80022958`, `0x80022204`, `0x800221c8`, `0x8002171c`, `0x80021858`, `0x80024468`, `0x800244c8` |
| `ai.c` | the aggression counter, `ai_decide_move`, `ai_continue_move`, the attack pickers | `0x80020b50`, `0x80020ee4`, `0x8002102c`, `0x800210d4`, `0x800211cc` |
| `turn.c` | the per-player update that produces the code and calls the handler | `0x80021d40` (human), `0x80020890` (CPU) |
| `ladder.c` | opponent selection, mirror costume, secret-dancer remap, cursor step, section end, the counter's seed / clamp / raise | `0x8001f15c`, `0x8001f5b4`, `0x8001f8b4`, `mode13_run` |
| `beat.c`, `chart.c` | the beat clock, the stage headers and streams | (`.claude/docs/mechanics/Timing.md`) |
| `animmap.c` | the move id to clip tables (`dancer_cmd`'s: moves `0..72`, states `100..182`, the 15 alternates, the two-part moves), read from the content's `moves.bdat` | `0x80030160` |
| `roster.c`, `records.c`, `cue.c` / `cue_sink.c` | the 14 dancer ids and the disc file names the loader's selector byte picks; the clear / unlock record (`mode_record_clear`) and its bytes in the save block; the sound-cue interface (`bust_cue_play`) | |

`app/battle.c` is the thin owner: it builds the gate word from the beat clock and the stream each tick, feeds the pad history, calls the turn updates, tracks each dancer's clip (start tick, length) and raises the clip-finished event, and runs the round-end sequence. Every battle sound goes through `bust_cue_play`; `drain_events` turns `bust_ctx` events into cues (reactions are queued and released on the third beat of the bar like `reaction_dispatch`) and empties the event list every tick (the table of event to voice slot and cue id is `.claude/docs/mechanics/Cues.md`).

## Data flow

```
platform keys -> rebind -> logical mask (BUST_PAD_*) -> battle_input()  -> pad history ring (PSX bit layout, rise/fall per frame)
clock tick -> gate word {BEAT, CONFIRM, TURN(stream level), CODE_EDGE, STREAM_END} -> turn update (confirm pulse only)
   human: ring -> matcher(free|turn lists) -> code           cpu: ai_decide / ai_continue -> code
   code -> score_active_turn | score_move_result -> score_word, gauge word, PlayerState, dancer command, events
dancer command -> battle clip state -> actor clip (anim id -> clip via animmap)
song end -> final clip -> clip finished -> score comparison -> PF_AHEAD -> ladder step -> next opponent id / run cleared / run lost
```

## State structs (offsets from the original)

`bust_player_state` (`PlayerState`, base `0x800687b0`, stride `0x14`):

| off | field | notes |
|---|---|---|
| `+0x00` | `last_move` | last move/clip id played |
| `+0x04` | `combo` | s16 |
| `+0x06` | `flags` | `PF_*` |
| `+0x08` | `chain_state` | last scored chain code (battle phase) / dancer state (end phase): union |
| `+0x0a` | `countdown` | windup / intro state (union) |
| `+0x0c` | `timing_err` | `\|age - 5\|` of the press, written by the human update, unread here |
| `+0x0e` | `energy` | attack stock |
| `+0x10` | `level` | enthusiasm level 0..6 (REST BEATS in the turn phase: union) |
| `+0x12` | `attack_param` | moveset index of the queued attack |

Globals mirrored in `bust_battle_ctx`: `score_word[2]` (`0x80068798`), `gauge_word[2]` (`0x80068790`), `moveset_index[2]` (`0x80068770`), `active_player` (`0x80068782`), `ai_counter` (`0x80068751`), `ai_used[2]` (`0x80068748`), `pad_scan_frames` (`0x800687a1`, 10), `pad_match_param` (`0x800687a4`), the gate word (`0x8006875c`), `beat_counter` (`0x80068498`), `beat_countdown` (`0x80068740`), the snapshot clock (`0x8006878c`).

Move records: record `c` of the table at **`0x80056754 + 8c`** is `{s16 enth, s16 score, u32 prompt}` (record 0 is the sentinel `{-1,-1,...}`), the same shape as a `MoveEntry`. Checked in the disassembly (`0x8002255c`: `0x8005675c + (code-1)*8`) and against the matcher lists (code 28's list entry points at the prompt held in record 28's `+4`).

Step records (what a "prompt" is): `{u8 n, u8 step[n], 0xff}`. Step byte = d-pad nibble in bits 7-4 (`0x10` up, `0x20` right, `0x40` down, `0x80` left) or face nibble in bits 3-0 (`1` triangle, `2` circle, `4` cross, `8` square).

## A run in the engine

`app/run.c` owns what happens between rounds. `bust_run_update` is called every frame after the ticks: while the battle is not in `BUST_PHASE_DONE` it does nothing; on a won round it calls `bust_battle_next_round` (ladder step + `begin_round`) and returns `NEXT_ROUND`, after which the app loads the next round (`round_load_begin`, `bust_setup_load_round`, `.claude/docs/engine/ARCHITECTURE.md` "Loading") and starts the new song; on `BUST_ROUND_CLEARED` (cursor 12) it records the clear (`bust_records_mark_clear`: `char_cleared[dancer]`, the two clear flags on difficulty above 0, the two unlock flags once both are set) and ends the run with `scene_kind 0x1b` (the ending movie and the credits); on a lost round it ends with `scene_kind 5` (the title) and records nothing. The end fires `bust_run_result_fn(user, &result)` once. There is no screen of the run's own after the end.

The round-end sequence (the banners, the win / lose clips, the finale song, the 499-step continue countdown) is `app/battle.c`; the pause menu's RETRY is `game/pause.c` with `bust_setup_reset_round`. The unlock flags are read by the front end's cell lock mask (`game/frontend.c`: `0x1f3e | clear_a | clear_b << 6 | unlock5 << 7 | unlock3 << 13`, `0x800a34ee`).

**Skipping Fever Time (the port's).** Start, a face button, the keyboard's CONFIRM or the pause's SKIP skip the bonus finale from the result's reaction that leads into it (`fin_due`: a 50000+ win at level 6, before `fin_state` 1) through DS_FINALE_IDLE: in a run (a stage follows) the round fades out over `BUST_FIN_SKIP_TICKS` (25 ticks, 0.5 s; `fin_state` 7) and ends as Cross does (state 6); in Free Play, versus, practice and the demo no stage follows, so the finale ends at once (state 6, no fade; the music and the crowd fall over 8 ticks) and the round's own prompt comes up over the stage. The fade subtracts a grey rising on a cubic (`bust_battle_skip_fade`) from the whole frame, the widescreen sides included (the GPU's subtractive mode, the HUD left out), the music and the effects' gains go down with it, the music fade and the crowd's fall start, a finale song not yet started stays unstarted, and the decided round goes on to the next load at once (no 100-tick linger) with the picture black. `tests/test_battle.c` covers Start in the cheer, Circle in the opening, Cross in the reaction; the debug console's `end fever` ends a round as a level-6 win.

Per-round reset (`begin_round` against the original): `ai_level_saved = ai_level` and `reaction_pending = 0xffff` are set; the clock, stream, scores, gauges, `PlayerState`, pad histories and `score_tier` are rebuilt from `bust_ctx_init`. The RNG state carries over, as `rand()` is never reseeded. The human's dancer, the difficulty and the cursor are per run.

## Implementation notes and gaps

| item | handling |
|---|---|
| `rand()` (`0x80050250`) | PsyQ LCG `s = s*1103515245 + 12345; (s >> 16) & 0x7fff`, seed a parameter (default 1) (`.claude/docs/mechanics/Random.md`); `bust_rng` is one struct |
| The fourth face button (cross) | the original's free / turn lists use all four face buttons. The port's pad mask has `BUST_PAD_CROSS` (`0x100`), the keyboard key `c`, and the controller's spare bottom button when unbound |
| Beat phase offset | the engine's `phase` becomes `n` at `time(n)`; the original's counter becomes `n+1` at `time(n)`. The engine keeps the RAM-verified phase; the dancer-command lead ticks use `bust_beat_time(phase + k)` as the original uses `beat_times[counter + k]`. Not verified against the original |
| `dancer_cmd` mask / tick semantics | the command is recorded (`start, anim id, mask, tick_off`); the mask becomes the dancer's blend cap (0x1000 when 0) and the clip's rate is fitted to `tick_off` ticks, the time to the beat the move is aimed at, at its header's sync points (`../mechanics/Placement.md` "The game frame and the clip clock") |
| Clip length | `keyframes * rate` ticks of the loaded clip. Not known: whether the original's `clip_advance` also counts blend frames |
| Level-0 free-section path at `0x800231b8` | not reconstructed in `decomp/`; free sections run the same two handlers as the original's `human_player_update`. Not known |
| What the unlock flags unlock | the flags are set and saved; the readers are overlay code. Inferred from the front end's lock mask: the secret dancer 12 needs `unlock_char5`, 13 needs `unlock_char3` |
| Difficulty | a setting (default 1; `--difficulty N`; the settings screen's row), read when the run starts; saved per slot at the block's `+0x28` as the original's card does. Not known: whether 1 is the original's default |
| The effects' palettes | as the original (`.claude/docs/mechanics/Effects.md` "Kind 1 (orbit)"): the orbit, the rising puffs and the flash draw from `kyotu00`'s page with `kyotu10`'s palette (`bust_hud_art.tex_fx`, the art set's `hud_page` fourth entry), the bursts with `kyotu12`'s (`tex_btn`); `bust_fx_sprite.pal` says which. A sprite's subtractive layer is drawn under it (the list is drawn last first) and a bird is mirrored by its movement against the camera's right (`bust_fx_sprite.move`) |
| Costume B for a mirror match | the loader's selector byte is `id \| 0x10` (`.claude/docs/mechanics/Runs.md`); `bust_setup_load_round` takes the `PLAYER3E` texture and `PLAYER4` mesh file for a dancer whose `alt_costume` is set, side 0 the `A` column and side 1 the `B` column (EXE name tables, RAM selector bytes `0x02 0x12`) |

## Tests (oracles)

- `test_exe_tables`: ladder rows, the 14 movesets, the matcher lists, the record table, read from the EXE image and checked against values read independently from the image and against the decomp's arithmetic; the frozen RAM's copy of the same tables must equal the EXE's.
- `test_matcher`: the step-record semantics of `pad_match_sequence` on synthetic histories, including the double-advance quirk, plus every list entry of the free / turn tables matched by replaying its own steps.
- `test_scoring`: both handlers' arithmetic (`score += r1*c`, `gauge += r0*256*(1 + c/2)`), chain acceptance, `player_reset`, `move_row_index` / `move_level_info` against the decomp's arithmetic over `1..0x23`.
- `test_battle_oracle`: the battle RAM's `PlayerState` array, score words, `moveset_index`, `ai_counter`, `pad_scan_frames` loaded into the structs; the level refresh from the RAM's gauge reproduces the RAM's level; the move tables in RAM equal the EXE's.
- `test_ladder`: ladder transitions from the decomp (`mode13_exit` arithmetic, the nudge table, remap 12 -> 5, mirror costume), and the RAM's row / cursor.
- `test_roster`: every dancer file name (112) and the stage names against the EXE's own name tables; the RAM's loader selector bytes (`0x02 0x12`) against `roster_selector(moveset, alt_costume)`.
- `test_run`: whole runs headless on the real disc: each round loads the EXE ladder's opponent, stage, mesh / texture files and costume; a mirror round loads `PLAYER4` / `PLAYER3E`; twelve wins clear the run (scene `0x1b`, hook once, record written); a lost round ends it (scene 5, no record); the secret dancer 12 mirrors opponent 5.
- `test_progression`: `mode_record_clear`'s truth table, the RAM's real record unpacked / packed and cleared again, the difficulty setting (range, settings screen row), and the slot's save block (record at `+0x10`, difficulty at `+0x28`, per slot, reloaded into the settings on selection).
- `test_cue`: reactions go to slot `0x17` on the third beat, heat is cue `0xf`, scoring and missing are cues over a whole round.
- `test_camera_oracle`, `test_chart_oracle`, `test_tempo_oracle` and the per-frame `test_*_replay` files check the camera, the charts and tempo, and the stage / effect scripts against the frozen battle RAM (`proprietary/re/SCES01313_battle_ram.bin`).

**Editions.** The rules are PAL's on every edition, the tick counts the edition's; the Japanese edition differs in one rule: a move rejected as too late in the beat is not armed, so its miss costs 0x300 and plays the idle command instead of clip 0x7c (`.claude/docs/decomp/japan.md` "The rules").
