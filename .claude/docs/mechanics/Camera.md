# The battle camera director

How the original's battle camera is driven, and how the engine reproduces it. Source: `decomp/a_800156c4_camera.c` (0x800156c4 slice), `.claude/docs/decomp/a_800156c4.md` "Battle camera", the EXE tables and the frozen battle RAM. Engine: `engine/src/game/camdir.[ch]` (pure, test `tests/test_camdir.c`), wired in `app/battle_setup.c`. Facts are read from the disassembly or RAM unless marked.

## What the original does

A mode word (`0x80061460`) selects the driver that writes the eye (`0x80061470`), target (`0x800613f0`) and roll (`0x80061490`) every game frame (the camera is called once per frame; `frame_dt` = 2 ticks of 20 ms in a battle). The drivers:

- `PATH` plays a camera-path section.
- `FOLLOW` is the score-driven duel camera (state 1) or a dancer follow (state 2).
- `TABLE` follows a row of the EXE cut table (`0x80051590`, 7 rows of 194 bytes; no caller in the director).
- `BLEND` blends between two poses.

`camera_director` (`0x80018634`) starts them:

1. `camera_init` plays the stage's intro path (section 0 of the stage's camera bin, the block list of the DFS's last raw entry) for 250 ticks.
2. When the path ends the director blends for 30 ticks to the neutral pose `(0, 752, 4000) -> (0, 752, 0)` (`0x80051ae0` / `0x80051af0`), saves it and starts the follow camera.
3. The duel camera (follow state 1): `d = score[1] - score[0]` clamped to +-0x3000; the pose is a function of `|d|` in three segments from the sine table `0x80051cc8`; at `d = 0` it is exactly the neutral pose, which is the frozen RAM's camera (`cam_mode = 2`, `follow_state = 1`, eye `(0, 752, 4000)`, target `(0, 752, 0)`, `cam_def_*` the same); the sign of `d` mirrors x; a wind-up / attack flag (`PlayerState.flags & 0x88`) in either player snaps to the neutral pose; eye and target ease by `>> 3` per frame (integer, so they stall within 7 units of the target).
4. On a change of the turn level (gate bits 2-3): level 0 restarts the follow camera, 1 / 2 play a random section of the generic table for the turn player (`cut_path(13 + rand % 8)`, duration `beat_times[16] - beat_times[0]`, the dancer's focus point as the offset block).
5. On the rising edge of gate bit `0x100` (the result reaction): the winner (`PF_AHEAD`) is framed by `cut_path(sel)` (duration `-0x800`), except that a CPU win frames the human loser with generic section `3 + rand % 3` (`0x80018e04..0x80018ec4`); nobody ahead calls `camera_reset_default` (`0x80019170`).
6. Gate bit `0x200` (the bonus finale): the solo timeline over `0x80051b00` (first threshold 93, a new random section every 32 steps; in 1 of 4 songs a random orbit camera near the end).

The camera's lead (measured on KAPO's stage with `battle_dump.lua`, the music clock `0x80097ac0` and the eye): the music clock is reset twice, when the battle mode starts (the camera starts with it) and again 10 vsyncs later when the XA song begins; the dancers and the beats run on the second. Against it the real camera is 12 ticks ahead for the whole intro (the engine at tick t equals the real at clock t - 12 within a unit; with the lead, 0). The engine starts the intro path 6 camera frames in (`BUST_CAM_LEAD_TICKS`, `app/battle_setup.c`). Inferred for the other stages (the lead is the CD's seek, which may vary).

## The generic section table

The table (`*(0x800615a0)`) holds the 21 camera-path sections of `DFS1/G_COMM_<lang>.DFS` sub-entry 0 (the pointer `0x800615a0` is the output record `decompress_to` `0x8001d110` fills, its end at `0x800615a4`; inferred). It is a block list (`{u32 size & ~3; payload}`, zero-terminated); each section is `{u16 count; u16 flags}` + records. Flags `0x4000` = 12-byte `{eye, target}` records, `0xc000` = 14-byte `{eye, target, roll}`. All 21 have `flags & 0xfff == 0`, i.e. the default projection distance `H = 0x180` (= 384, the mesh `H`); counts are 60..240. The stage's own table is the same format (every stage has one section of 130..180 records; ROBO's has at least 12).

## Checked against the real game

`engine/tests/test_camera_replay.c` replays per-frame captures (`tools/trace/battle_dump.lua`: the camera state `0x80061300..0x800614a0`, the director's inputs, the dancers' fields and node heights) of FRIE's, ROBO's, a full scripted FRIE battle (`BD_PLAY=1`), STRI as player 1 against FRIE (2437 of 2437 changed frames, the result not reached), HIRO as player 1 on stage 5 in a played round (2951 of 2951; with a long lead the duel camera rests on its close shot of the leader, eye `(-1331, 340, 2492)`, target `(-784, 943, 0)`), KITY as player 1 on stage 2 played to her win (4171 of 4171: the result shot and the finale's timeline) and of two song ends. In that finale the real sections aim well above the dancer at times: at battle frame 7841 the eye is at y 999, the target at y 1384, her root at y 869 and her head node at 1224, the root 27.6 degrees under the view's axis where the frame's lower edge is 17.4 under it (her hips out of the picture, her head in its lower half); the aim returns as the section goes on. The region's first word, `0x80061300`, is the pose pass's node counter, not the camera's: it differs between a game frame's two vsyncs with some dancers and is left out of the change test. Loading a frame's camera state into `game/camdir`, running one frame and comparing the whole next state matches every changed frame. Covered: the intro path, its blend, the duel camera (follow state 1) through score changes, the turn cuts of both tables, the result shots (gate `0x100`: the winner's section and the reset), the next round's `camera_init` and the solo timeline (gate `0x200`: entry, waits, sections). The runs did not draw the 1-in-4 orbit camera, whose port uses the integer `RotMatrix` `0x8001dfac` and the s16 matrix-vector product `0x8004af80`; it is unchecked against a capture.

From the replay and the EXE:

- Gate bit `0x200` is written after the camera like `0x100` / `0x800`: on its first frame the real `cam_gate_prev` (`0x800613a8`) is `0x540`, without it, and `tl_last_pick` (`0x80061376`) is still the stale 0; the entry stores (`0x800191a8..0x800191d8`: `tl_idx` 0, `tl_last_pick` -1, `tl_wait_start` 0, `tl_free_cam` = `(rand() & 3) == 0`, `tl_wait_zero` 0) run the frame after.
- Follow state 2 and the table driver are unreachable (the EXE and the RAM of twelve battles, HEAT as player 1 against each stage's dancer, plus the frozen FRIE RAM): the only non-zero store to `cam_follow_state` (`0x80061400`) is `0x8001749c` in `camera_follow_update` (`0x8001746c`), taken when its argument is non-zero; its two callers are `camera_follow_start` (`0x800185bc`, called at `0x800189ec` and `0x80018a54`, both with 1) and the per-frame dispatch at `0x800197bc` (argument 0: continue). The table driver (`0x80017f80`) is started with a non-zero row only through `0x800185e8`, which has no `jal` and no stored pointer anywhere in the EXE or in the loaded overlays (PET's and SHOP's overlays not scanned); the dispatch's `0x800197cc` passes 0. The engine keeps both ports; no capture can exercise them.
- Timing: the director runs before the frame's scoring and dancer updates. It reads the gate, music clock and beat times of its own frame, but the scores, `PlayerState.flags` and the dancers' positions, aims and clips as they were at the end of the previous frame. Of the gate, the beat code (`b_8001be08_beat.c`) writes its bits before the camera, but the dancer and turn code write `0x100` and `0x800` (`b_8001be08_dancer.c`, `c_80022958_turn.c`) after it, so the result shot starts one frame after its bit is set. The engine's director runs after its frame's tick, so `camdir_env_fill` (`app/battle_setup.c`) gives it the scores, the players' flags, the dancers' places and clips and the gate's bits `0x100` / `0x200` of its frame before (`cam_late`), the gate derived from its own phases. The result's bit and the winner's result clip so reach it together, as in the original: the result shot's test of that clip (`result_shot`) is made on the bit's first frame (`tests/test_camera_rounds.c`).
- `vec_lerp32` (`0x8004a920`) truncates to 16 bits and floors the two products separately (`decomp/Functions.md`); with a single floor the camera paths drift by a unit in most frames.
- Stage 11's turn cuts (`0x80018634`): the offset takes the dancer's aim height when `(stage != 11 || flag5 != 0) && mode == FOLLOW`. On ROBO's stage the non-special dancer's cut keeps its root height; the special ROBO's takes its aim.
- The camera shake has a writer outside the director: ROBO's hand hook `0x801da930` sets `cam_shake = 0x18` on command `0x834` (the special ROBO's landing); the engine's per-dancer `camera_shake` component (`engine/scripts/data/dancers/<code>.bdat`).

### A whole round, end to end

`engine/tests/test_play_oracle.c` (`mechanics/Placement.md` "A played round") also compares the camera when a capture has the eye and target among its regions (`0x80061470:0x10`, `0x800613f0:0x10`): the engine's own round, given the capture's pad and rand words, against the real eye and target on every tick. A turn's cut is a section drawn at random, so where a cut's first step leaves the real eye the step is run again at other draws until it is the real shot.

- HIRO as player 1 on FRIE's stage (`play_p1hiro_frie_cam`, a played round with both dancers' turns): past the intro every tick is within 24 units of the real eye and target (6800 of 7065 ticks; the 265 apart are the intro), the duel camera exact on every tick, both turn cuts the real shots for their whole length. The aim heights (`+0x43dc`) are the real ones: HIRO 950, FRIE 782.
- HEAT against STRI (`play_messy_stri`): the same, 5 to 7 cuts.
- The intro is 4 ticks early in the HIRO capture: its real lead on the music clock is 8 ticks, where KAPO's stage measured 12 ("the lead is the CD's seek").
- FRIE against KAPO, the four captures: past the intro every tick is the real eye and target, turn cuts included. `play_kapo`'s tick 5100 is a turn handed straight from player 2 to player 1 (gate `0x008` to `0x025`, an 8-beat turn): a level change, so a new section for player 1, as rule 4 says. A turn's draw can land on the section already playing, which then starts over: `test_play_oracle.c` counts a path section whose phase starts over as a cut, as it counts a change of mode or section, and checks that no tick past the intro is apart.

## Engine

`bust_camdir_frame` runs once per game frame (2 ticks); `bust_setup_step_camera` runs it from the battle's state (gate bits from `ctx.gate` and the phase, scores, `PlayerState.flags`, `beat_times[0]` / `[16]`, the shared rng) and interpolates the placement between the last two camera states for rendering. `--cam` still pins a fixed camera.

Approximations in the engine's environment (`camdir_env_fill`):

- `CH_CAM_X` = -0x310 / +0x310 (`-0x210` / `+0x210` for dancer 10).
- The head-node heights are FRIE's rest-pose world y of nodes 12 and 8 (1199, 1062), read from the RAM; live they follow the animation. They stay FRIE's for every dancer; only the 1-in-4 solo orbit camera reads them.
- The clip-root deltas of the special clips (`0x4d / 0x4e / 0x4f`) come from the dancer's clip (`cd_clip_root`: first or last stored keyframe, halved, / 8 in stage 11), not the original's round-up-to-rate seek (inferred equal).
- The kind-10 partner root is the dancer's root shifted outward (inferred from one real-game sample, KAPO as player 1, `tools/trace/pair_probe.lua`: roots x -530 and -1424; the partner's offset is given in "The dancers' camera inputs").
- The port's resting shot for a special stage's round with no special dancer (two small dancers on their markers: versus without ROBO, which the original never plays, its versus not offering the stage): the director's generic resting shot `(0, 752, 4000)` is level with the ground among the buildings, so the follow state and the intro's end pose take `bust_camdir_env.rest_eye` / `rest_target` instead, the middle of the two homes from 1250 above and 3400 in front, aimed 50 over it (`battle_setup.c` `camdir_rest_fill`; on ROBO's stage `(0, 2250, 1894) > (0, 1050, -1506)`, both dancers inside the 4:3 frame). It swings round the dancers' middle toward the leader's side by the score's lead clamped to `0x3000`, an eighth of a turn there (the eye on a circle of the shot's own distance and height, the aim kept on the middle; on ROBO's stage `(∓2404, 2250, 898)` at the full lead), eased by an eighth a frame: both dancers stay in view, the leader the nearer. The turn cuts and the result shot are the original's. Not in practice or the Dance View.
- `CH_FLAG5` is set for the opponent (side 1 has flag5 = 1, side 0 has 0 in every real-game capture), which is what marks the special ROBO dancer (kind 11 with flag5).

## The dancers' camera inputs

Read from the disassembly of the placement init `0x800322f4..0x8003237c` and captures of STRI and KAPO as player 1.

- The aim height `+0x43dc` (CH_AIM_Y, the result shot's and the follow camera's y): the placement init scales node 0's rest translation (`CharStruct + 0x2c..0x34`) by the placement scale (`0x80055950[id]`), `>> 12` toward zero, into `+0x43d8 / dc / e0`; dancer 3 then adds the scale to the y. Real values: STRI 1031, FRIE 782, KAPO 703, each node 0's rest y x its scale (33262 x 127, 24285 x 132, 23236 x 124, `>> 12`). Engine: `battle_setup.c` `camdir_env_fill` from the actor's mesh, `aim_plus_scale` in `data/dancers/ham.bdat`. A fixed 782 would aim a taller winner's result shot low and cut his head.
- KAPO's partner stands 0x200 outside him (`q1` A_POS minus `p1` A_POS: -512 in 4851 of 4858 frames, -896 in 4 during the pair clip); the director frames their midpoint. The engine's `couple.partner_x` is in `data/dancers/kapo.bdat`.
