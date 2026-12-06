# Move prompts: the pad input each move asks for

How a move is entered: the step records that hold each move's button sequence, the matcher lists that select them, the original's input map, and the opponent ladder table that sits next to them in the EXE. Addresses are EXE virtual addresses (load `0x80010000`; file offset `= vaddr - 0x80010000 + 0x800`).

## The prompt lists are step records

The move table is `{s16 enth, s16 score, u32 prompt}` at `0x80056754 + 8*code` (`mechanics/Scoring.md`). The prompt is a step record `{u8 n, u8 step[n], 0xff}`, the format `pad_match_sequence` `0x8002a20c` consumes: byte 0 is skipped as a header, then the step bytes, then the `0xff` terminator.

A step byte is a d-pad nibble in bits 7-4 (`0x10` up, `0x20` right, `0x40` down, `0x80` left, compared for equality with the held d-pad on a frame where the d-pad changed) or a face nibble in bits 3-0 (`1` triangle, `2` circle, `4` cross, `8` square, same rule). The face buttons are not interchangeable: the lists use all four, and which list is searched depends on the held face nibble (`0x80055024` masks `05 0c 06 09 03 0a 04 01 08 02`).

## The matcher's lists

- The free lists `0x80056cf4[moveset]` (all `0x80055f54`): plain codes 1-35, attack 110, steal 170, each list led by a decoy record `{steps of three presses, -1}`.
- The turn lists `0x80056d2c[moveset]`: chain codes 50-53, 60-63, 70-73 of the dancer, with the same decoys.
- Each is `u32[10]` list pointers (`0xffffffff` = none) to `{u32 steps, s32 code}` records ending in a null `steps`.

Checked against the EXE and the frozen RAM by `engine/tests/test_exe_tables.c` and `test_matcher.c`.

The engine's matcher is `engine/src/game/matcher.c` (`bust_match_sequence`, `bust_matcher_find`), with the tables in `game/tables.c`. `tools/dev/verify_render_claims.py` re-reads the move table, the prompt pointers and the chart from the EXE.

## The original's own input map

The original keeps no per-device input map in RAM. `0x80040cf0` (the code at `0x80040d80` lies inside it) is the library's reverb-mode setter (Inferred: libspu `SpuSetReverbModeParam`, from the mode range, the `0x100` flag, the `0x44`-byte register blocks and the echo/delay defaults). It takes a struct `{mask, mode, …}`, strips bit `0x100` from the mode (`0x80040d58`–`0x80040d64`), requires mode < 10, checks the word `0x80059dd0[mode]` with `0x8003e250`, stores the mode to `0x80059d64` and copies the `0x44`-byte block `0x8005a380 + mode * 0x44` to the stack; mode 7 sets `0x80059d6c` and `0x80059d70` to 127, mode 8 sets `0x80059d6c` = 127 and `0x80059d70` = 0, other modes clear both. Blocks 1..9 hold reverb register values (block 1 starts `007d 005b 6d80 54b8`; only block 0 is zero); `0x80059dd0` holds work-area addresses (`0xfffe`, `0xfb28`, …).

The original has no player-facing button remap: the pad's raw word is read, inverted and edge-detected at `0x80029fb0` (`nor` at `0x8002a024`, edges `0x8002a038`–`0x8002a048`), and the face nibble comes from that word. The port's rebind is its own feature (`.claude/docs/engine/`).

## The opponent ladder table

`0x80054ce8` is not a move chart. `[row*12 + cursor]` is the next opponent's dancer id (= stage id), stored by `chart_move_build` `0x8001f5b4` to the opponent's `moveset_index` (`0x80068770 + 4*opponent`) and to `stage_id` (`0x80068752`). The cursor steps once per won round, not per bar. Rows 0..3 (dancer ids; names in `mechanics/Runs.md`) are the ones `mode13_init` (`0x8001f15c`) draws from (`rand() % 4`). The table is 4 x 12 bytes (`0x80054ce8`–`0x80054d17`); the armed-miss filler-clip table `0x80054d18` (`s8[moveset*8 + rand() % 8]`, read at `0x8002282c` and `0x80022d90`) follows it (`.claude/docs/decomp/b_8001be08.md`).

```
row 0:  0  2  4  8  6 10  3  7  9  5  1 11
row 1:  2  3  6  9  7 10  5  8  4  0  1 11
row 2:  9  4  5  6  7 10  8  3  0  1  2 11
row 3:  8  4  9  6  7 10  0  5  1  2  3 11
```

The ladder level is separate from the dancer level (0-6), which is recomputed every frame from the enthusiasm gauge via the threshold table at `0x80054f80` (`mechanics/Enthusiasm.md`).

## The move to clip mapping

The prompt gives the buttons; the animation the dancer plays is selected separately, by the per-player animation state machine, from the e1 clip set through the move-id tables (`.claude/docs/decomp/e_8002f628.md`, `formats/Animations.md`).
