# Beat and confirm-window timing

The beat clock of a battle: the tick rate, the per-beat time table and how it is built from a per-stage chart stream embedded in the EXE, the move codes of that stream (whose turn it is), the confirm gate that accepts a move, and the port's press-timing setting. Addresses are EXE virtual addresses of the EU build (`SCES_013.13`) unless noted. "20 ms" below is the tick rounded; the exact rate is in "The tick rate".

## The tick rate

The tick is one vblank of the console the edition ran on: PAL 53.203425 MHz / (3406 x 314) = 49.7468 Hz (20.1018 ms), NTSC 53.693175 MHz / (3413 x 263) = 59.8173 Hz (16.7176 ms). A tick is not exactly 20 ms. The NTSC-U build's chart streams carry the same songs in 60 Hz-class ticks (start tick and span M about 1.2025 times PAL's; N and the codes unchanged), and every other tick count in the battle code is the same number counted at the NTSC vblank: the table and the consequences are in `.claude/docs/decomp/ntsc.md` "Timing".

Method: `tools/formats/xa_tick_fit.py`, over each song as the engine decodes it (`--music K --music-wav`, raw XA). For each candidate tick it finds the phase that puts the most onset strength on the chart's beat grid (`phase + i * M/N * tick`) and scores it. A wrong tick drifts the grid off the beat as the song goes on; 0.5 % is more than a beat over a 110 s song. Results for the twelve stages' vocal charts (song K = stage K), with PAL's and NTSC-U's M on the same audio:

| stage | PAL M / N | PAL fit (Hz) | NTSC-U M | NTSC-U fit (Hz) |
|---|---|---|---|---|
| 0 | 5459 / 256 | 49.760 | 6565 | 59.843 |
| 1 | 5209 / 192 | 49.741 | 6264 | 59.816 |
| 2 | 6566 / 264 | 49.739 | 7896 | 59.814 |
| 3 | 5209 / 192 | 49.738 | 6264 | 59.810 |
| 4 | 5516 / 192 | 49.738 | 6633 | 59.810 |
| 5 | 6614 / 292 | 49.751 | 7953 | 59.823 |
| 6 | 6378 / 256 | 49.750 | 7670 | 59.828 |
| 7 | 6151 / 272 | 49.767 | 7397 | 59.848 |
| 8 | 6343 / 244 | 49.762 | 7628 | 59.844 |
| 9 | 6822 / 320 | 49.738 | 8204 | 59.812 |
| 10 | 6948 / 256 | 49.757 | 8355 | 59.834 |
| 11 | 5628 / 264 | 49.740 | 6768 | 59.816 |
| mean | | **49.748 ± 0.003** | | **59.825 ± 0.005** |

The scores at the fit are 89 to 173. At an exact 20 ms they are 13 to 17: the grid smears over the song. The means sit within 0.005 % (PAL) and 0.013 % (NTSC) of the consoles' vblanks, under one tick over a 140 s song. The NTSC-U / PAL ratio of the charts' M (1.2024..1.2026, `.claude/docs/decomp/ntsc.md`) is the vblanks' ratio (1.20244), not 6/5, so the charts were authored, and PAL's converted, against the real video rates (inferred from the ratio). Engine: `BUST_TICK_HZ` = `bust_region_vblank_hz()` (`engine/src/game/beat.h`, `region.c`; `.claude/docs/engine/REGIONS.md`).

### The tick counter

The beat table's time unit is the vblank tick. The counter `0x80097ac0` (and a sibling `0x800674e8`) is bumped by the callback `tick_callback` `0x8001dda8`, registered once at boot as HAL channel 4 (`0x8001d9c4`; no static callers); `beat_handler` (`0x80021a28`) polls it against `beat_times`. The rate is the one measured above: 49.7468 Hz on the PAL disc.

## Beat counter and the REST BEATS HUD

The `REST BEATS` HUD is drawn by `beat_bar_hud` `0x80032964` (the label at `0x80032e94`–`0x80032ef4`, text slot `0x18`; Italian adds entry 105 in slot `0x19`). UI strings are not loaded by direct address; they go through a localized pointer table at `0x80055480` (253 entries), indexed `table[lang]` where the language byte is `lbu …, 0x1498(fp)` (E/F/G/I/S adjacency). `REST BEATS` is entry index 100 (`0x80055610`).

Two numbers are drawn (disasm `0x80032d9c`–`0x80032ddc` and `0x80032f88`–`0x80032fa0`):

- The LEVEL figure, into text slot `0x15`: `min(level + 1, 7)`, where `+0x10` of the per-player state struct (base `0x800687b0`, stride `0x14`) is the dancer level (0..8 in practice, as in battle; `Enthusiasm.md` "The level halfword at struct `+0x10`"). At `0x80032d98`:

```
v0 = lh [0x800687b0 + 0x14*player + 0x10]   ; the dancer level
s0 = v0 + 1
if (s0 >= 8) s0 = 7                          ; clamp displayed value to 7
draw_number(s0)                              ; jal 0x8001eb3c
```

- The number beside `REST BEATS` is `beat_total - beat_counter` (`s16 0x800687da - s16 0x80068498`), drawn into slot `0x1a` (Italian) or `0x19`.

### The per-beat gate and the practice level clamp

The per-frame turn state machine, `turn_beat_handler` `0x80032fdc`, clamps the level halfword `+0x10` to `[0, 8]` each frame (`slti …, 9` → clamp high to 8 at `0x80033048`; `bgez` → clamp low to 0 at `0x8003305c`). It has two writers: the clamp (`0x80033048` / `0x8003305c`) and `sh s4, 0x10(v0)` at `0x80034084` (indexed by the active-turn byte at `0x80068782`). No `lh +0x10 / addiu -1 / sh +0x10` decrement pattern exists anywhere in the EXE.

The per-beat / confirm gate is the global state bitfield at `0x8006875c`, bit `0x2` (the same gate the self-miss decrease routine and the attack-promote routine `0x8002171c` test). `turn_beat_handler` only advances its per-bar logic when that bit is set (`andi 2; beqz` at `0x80033068`).

## The confirm gate (bit `0x2`): a one-frame pulse 5 ticks past the beat onset

A binary scan for stores to `0x8006875c` finds 24 store sites, but only one is preceded by an `ori …, 0x2`: the store at `0x80021cb8`, fed by `ori v1, v1, 2` at `0x80021ca8`. So a single site sets bit `0x2`. Its guard chain (`0x80021c5c`–`0x80021cb8`) sets the bit only if all three tests pass; any failure jumps to `0x80021cac`, which instead clears bit `0x2` only (`addiu a0, zero, -3` → `and v1, v1, ~2`):

```
v1 = lhu [0x80068498]                 ; phase (beat index)
if (v1 & 3) != 0      goto clear      ; 1. phase must sit on an exact 4-unit (4/4 confirm) beat
if (lh [0x80068760]) < 5  goto clear  ; 2. sub-beat tick offset g2 must be >= 5 ticks past onset
if sext16(v1) < lh [0x80068488]  goto clear   ; 3. phase must have reached the threshold
[0x80068488] += 4                     ; advance threshold one confirm-period (self-disarms, see below)
v1 |= 0x2                             ; set the gate
[0x8006875c] = v1
```

The `(phase & 3) == 0` test fixes the gate to every 4th beat (the 4/4 confirm beat). Test 2, `g2 = [0x80068760]`, is not an exact-boundary condition: `g2` is a sub-beat tick offset (decoded below), and the gate only arms once `g2 >= 5` ticks (about 100 ms PAL) past that beat's onset. Test 3 then advances `threshold += 4` to `phase + 4`, so on the next frame test 3 fails (`phase < threshold`) and the gate clears: bit `0x2` is a single-frame pulse, fired at the first frame where `g2` crosses 5 on the confirm beat. The original's confirm instant is therefore about 5 ticks (about 100 ms) after the beat onset, one frame wide.

### Guard 2 (`g2`, `0x80068760`): the sub-beat tick offset

`g2` is written every frame in the per-beat update at `0x80021bec` (`sh v1, [0x80068760]`), preceding the gate chain. The value is computed (`0x80021ba4`–`0x80021bec`):

```
g2 = framecounter[0x80097ac0] - beat_time_table[0x800684b0 + (phase-1)*2]
```

That is the ticks elapsed since the previous beat's scheduled onset (the beat-time table from "How the table is built"). So `g2` ramps `0 → ~21..29` across each beat (the step `M/N` is per stage, 21.32 to 28.73 ticks/beat) and resets when `phase` advances. It is not an intro/turn count.

The same routine maintains the late-window bit `0x80`: set while `T - w <= clock <= T` with `T = beat_times[threshold - 1] + 5` and `w = s8 0x800687a1` (`pad_scan_frames`, ticks). `T` is the instant the confirm pulse arms, so `0x80` is an approach window of `w` ticks ending at the confirm instant; `w` is also the number of pad-history frames the human update scans (`decomp/b_8001be08.md`). `w` is 10, stored by `beat_table_build` (`0x80025400`, once at every song start; the only store to `0x800687a1` in the EXE).

Two display/state routines read `g2` as a sub-beat phase to time visual transitions: `g2 < 9` at `0x8002381c` and `g2 >= 5` at `0x80023c9c` (REST-BEATS / prompt-swap timing). They are not gameplay-critical.

## What drives the phase: a per-beat time table, not a BPM constant

Phase advance lives at `0x80021a74`: it reads `phase = lh [0x80068498]`, uses it as a halfword index into a per-beat time table at `0x800684b0` (`tbl[phase] = lh [0x800684b0 + phase*2]`), and compares that scheduled time against the free-running counter `lw [0x80097ac0]`. When the counter reaches `tbl[phase]`, phase advances (`sh phase, [0x80068498]` in the `0x80021aa8`+ block). Beats are scheduled by an explicit table of per-beat times: tempo is data, loaded into RAM per song at `0x800684b0` (no fixed-displacement stores populate it; it is filled via a computed base at song load), not a BPM literal in code. The unit is the vblank tick.

The handler runs once a game frame, two vblanks (`frame_dt` 2), and reads the music clock then: in a played round's per-vsync capture every change of the gate word and of the beat counter falls on an even clock (HIRO's stage: the counter steps at 626, 650, 676, 702; the confirm pulses at 706, 810 ... and, where the instant `beat_times[k] + 5` is odd, a tick later: 3826 for 3825). The pulse lasts that game frame, the move's `ticks_to_beat` is counted from its clock (103 after such a pulse, 104 otherwise), and the pad history it scans ends at that vsync's sample. Engine: `beat.c` `bust_beat_tick` steps the counter and raises the pulse on the even ticks only; `tests/test_play_oracle.c`.

`0x80068498` is the number of onsets passed, not the index of the current beat. `beat_handler` (`0x80021a28`) increments it once `music_clock >= beat_times[counter]`, so after the onset of beat *k* it holds *k* + 1, `beat_times[counter]` is the next onset and the sub-beat offset is `music_clock - beat_times[counter - 1]`. The confirm (`counter % 4 == 0`, offset >= 5, counter >= threshold) therefore fires 5 ticks after `beat_times[3]`, `[7]`, `[11]`…, and a move's `ticks_to_beat(3)` = `beat_times[counter + 3] - clock + 5` spans 4 beats. Checked against the HEAT vs HIRO battle RAM (stage 8, `beat_times` 623 649 675 701…): counter 0 at clock 376, 3 at 676, 14 at 976 (threshold 16); `DancerCtrl.clip_ticks` 104 = 4 x 26 after a confirm. `engine/tests/test_beat.c` checks the RAM values.

## How the table is built: uniform beat spacing from a packed song param

The table at `0x800684b0` is generated at song start by the routine around `0x800254f0`–`0x80025618` (the same init block that resets phase, gate, `g2`, and seeds the threshold). It takes a pointer arg whose first halfword `lh [a0]` is a packed song timing param:

- low byte → `[0x80068740] = (param & 0xff) + 1` the beats-remaining countdown (the same variable as "The low byte is a BEAT count"); `hw[3]` is the opening section's code, whose high byte is 0 in all 24 charts;
- high byte → the turn level, in bits 2–3 of the gate bitfield `0x8006875c` (`0x4`/`0x8`), as in the stream consumer: `gate = (gate & ~0xc) | (hw[3] >> 8) << 2` (`0x80025548`–`0x80025564`); the routine then overwrites the gate with `gate = 0` at `0x80025674`.

The first loop (`0x80025598`–`0x800255b8`) fills consecutive halfwords from `0x800684b0` with fixed-point linear interpolation:

```
entry[i] = base + (i*total_ticks + count/2) / count     ; i = 0 .. count, round-to-nearest
```

These are evenly spaced beat onsets `start + round(i × total_ticks / count)`. The pointer increment `addiu a1, 2` sits in the `beqz` branch delay slot (`0x800255bc`), so it runs every iteration and the writes are consecutive (a one-shot read of the loop body looks as if it overwrites `[0]`; it does not). The schedule is uniform beat-interval times, derived from `(start_tick, total_ticks, count)`. The second loop (`0x800255dc`–`0x80025614`, `slti …, 7`) extends the table by six entries at the first beat's spacing, `tbl[N + j] = tbl[N] + j * (tbl[1] - tbl[0])` (j = 1..6; RAM 265..270 = 7110..7235 in steps of 25 for stage 2), so the lookups `counter + 3` / `+ 7` past the last onset stay on the grid. Nothing writes past entry N + 6; the battle RAM holds 0 there (entry 271 on). The engine's `bust_beat_time` (`game/beat.c`) returns the same table, the six entries and the 0 after them included; `tests/test_chart_oracle.c` compares its N + 8 entries with the RAM's.

Init seeds in the same block: `phase [0x80068498] = 0`, `g2 [0x80068760] = 0`, gate `[0x8006875c] = 0`, and threshold `[0x80068488] = 4` (`sh 4` at `0x80025660`), so the first confirm gate is armed at phase 4, consistent with the `phase & 3 == 0` / `+= 4` cadence above.

### Field roles

In the interpolation loop, `a0` accumulates `+= M` per step (numerator `i*M`), `a3 = N/2` is the rounding bias, and `div s0, v1` divides by `v1 = sext16(N)`. The base `a2 = t2 = hw[0]`. So:

- `hw[0]` = start tick (base), → `0x80068756`
- `hw[1]` = M = total tick span (numerator, "total_ticks"), kept in `a2` → `0x8006873e`
- `hw[2]` = N = beat count (divisor), kept in `a1` → `0x800687da`; the loop runs `i = 0..N`, so N+1 entries

N is the song's total beat count (`N/4` = bar count, since the gate fires every 4th phase unit, i.e. 4/4).

Decoding the 24 embedded streams gives a step `M/N` from 21.32 to 28.73 ticks per beat for the twelve vocal charts (104.4 to 140.7 BPM at 50 Hz; the exact tick rate is in "The tick rate") and from 21.12 to 28.75 over all 24 (chart 21: 6758/320; chart 16: 5520/192). Each stage's song has that stage's beat, measured from the decoded XA audio (below).

| stage id | code | base | M | N | M/N (ticks/beat) | BPM @50 Hz | bar (s) | bars |
|---|---|---|---|---|---|---|---|---|
| 0 | HEAT | 678 | 5459 | 256 | 21.324 | 140.69 | 1.706 | 64 |
| 1 | STRI | 794 | 5209 | 192 | 27.130 | 110.58 | 2.170 | 48 |
| 2 | FRIE | 519 | 6566 | 264 | 24.871 | 120.62 | 1.990 | 66 |
| 3 | HAM | 442 | 5209 | 192 | 27.130 | 110.58 | 2.170 | 48 |
| 4 | KERY | 464 | 5516 | 192 | 28.729 | 104.42 | 2.298 | 48 |
| 5 | SYOW | 724 | 6614 | 292 | 22.651 | 132.45 | 1.812 | 73 |
| 6 | PINK | 499 | 6378 | 256 | 24.914 | 120.41 | 1.993 | 64 |
| 7 | KITY | 723 | 6151 | 272 | 22.614 | 132.66 | 1.809 | 68 |
| 8 | HIRO | 623 | 6343 | 244 | 25.996 | 115.40 | 2.080 | 61 |
| 9 | GAS | 508 | 6822 | 320 | 21.319 | 140.72 | 1.706 | 80 |
| 10 | KAPO | 540 | 6948 | 256 | 27.141 | 110.54 | 2.171 | 64 |
| 11 | ROBO | 680 | 5628 | 264 | 21.318 | 140.72 | 1.705 | 66 |
| 12 | — | 678 | 5459 | 256 | 21.324 | 140.69 | 1.706 | 64 |
| 13 | — | 765 | 5209 | 192 | 27.130 | 110.58 | 2.170 | 48 |
| 14 | — | 519 | 6566 | 264 | 24.871 | 120.62 | 1.990 | 66 |
| 15 | — | 432 | 5211 | 192 | 27.141 | 110.54 | 2.171 | 48 |
| 16 | — | 464 | 5520 | 192 | 28.750 | 104.35 | 2.300 | 48 |
| 17 | — | 725 | 6615 | 292 | 22.654 | 132.43 | 1.812 | 73 |
| 18 | — | 497 | 6378 | 256 | 24.914 | 120.41 | 1.993 | 64 |
| 19 | — | 890 | 6142 | 272 | 22.581 | 132.85 | 1.806 | 68 |
| 20 | — | 937 | 6343 | 244 | 25.996 | 115.40 | 2.080 | 61 |
| 21 | — | 503 | 6758 | 320 | 21.119 | 142.05 | 1.690 | 80 |
| 22 | — | 540 | 6948 | 256 | 27.141 | 110.54 | 2.171 | 64 |
| 23 | — | 680 | 5628 | 264 | 21.318 | 140.72 | 1.705 | 66 |

Rows 12..23 are the alternate charts of stages 0..11 (the pointer table has 24 entries; `stage + 12` is selected by the alternate-song flag, `Options.md` "The alternate song").

### The stage id order

The stage id is the order of the stage file-name table (`0x80059a50`; `0x80059b10` is its last language's copy): HEAT, STRI, FRIE, HAM, KERY, SYOW, PINK, KITY, HIRO, GAS, KAPO, ROBO, and the stage id is the index (`loader_stage_id` indexes `lang * 12 + id`). The RAM's stage struct holds 2 for the FRIE battle (`.claude/docs/decomp/Functions.md`), and the character file tables give the dancer id the same order (`engine/src/game/roster.c`, `engine/tests/test_roster.c`); the EXE's dancer-name table at `0x80054d98` is listed in reverse roster order.

The stage id is the music channel: `0x80021954` reads it from `0x80068752` and passes it to `xa_open` `0x8003c8d4`, +16 for the alternate-song flag at `0x800615d4`; `channel >> 3` names the XA file, `channel & 7` the interleave class (`formats/Audio.md` "The stage → song mapping").

### The music agrees with the chart

Decoding the XA and measuring each song's onset autocorrelation against each stage's tempo gives, for every one of the twelve stages, the highest score at that stage's own tempo: the chart and the song are two views of one tempo, and the song a stage plays is the one at the stage's tempo. The check lives in `engine/tests/test_chart.c`.

The claim is comparative: each stage's song is scored against all twelve stages' tempos, and it must win against its own. It is not an absolute threshold, and the score at a correct tempo can be lower than the score at a wrong one that happens to be a multiple of it. Two traps:

- Do not mean-subtract the onset envelope before the autocorrelation. The autocorrelation of the raw envelope is the signal; removing the mean collapses every score to noise and makes correct stages look wrong.
- Do not search a wide BPM range for the strongest peak. The envelope's autocorrelation has a strong peak at a multiple of the beat (measured: 158.2 BPM when the chart says 140.7, and 79.1 = 158.2/2 beside it), so a free search finds the multiple, not the beat. Comparing against the other stages' known tempos is what makes the test sound.

## Where the chart comes from: a per-stage stream embedded in the EXE

The table-build entry `0x800253d0` selects the chart by stage id `s0 = lh [0x80068752]` and a per-stage pointer table at `0x80051530` (24 pointers, one per stage; `stage + 12` is the instrumental chart selected by `alt_song_flag`): `chart_ptr = lw [0x80051530 + stage*4]`. The pointer targets EXE data just below the table (`0x800512e0`–`0x80051508` for stages 0–23), so the chart/tempo data ships inside the executable, not in the `XA` files.

Each stream is a halfword sequence consumed head-first (`0x800254c8`+); the cursor is saved at `0x80068788` / `0x8006877c` and advanced per code:

```
hw[0] -> [0x80068756]          ; start tick (base), interpolation a2
hw[1] -> [0x8006873e]   (a2)   ; M = total tick span (interp numerator)
hw[2] -> [0x800687da]   (a1)   ; N = beat count (interp divisor)
hw[3] -> packed param (lh[a0]) ; low byte+1 -> beat-count field 0x80068740, high byte -> gate flags
hw[4..] move-code stream       ; entries are (level<<8 | k): 0x108,0x208,0x110,0x210,… (level = the turn, k = beats)
```

Observed heads: stage 0 `@800512e0`: `0x2a6, 0x1553, 0x100, 0x40, 0x108, 0x208, …`; stage 9 `@800513b4`: `0x1fc, 0x1aa6, 0x140, 0x80, …`; stage 11 `@800513e0`: `0x2a8, 0x15fc, 0x108, 0x20, …`. The trailing `0xLLkk` halfwords are `(level<<8) | k` codes.

## The per-stage stream's move codes

Each stage's stream is a four-halfword header followed by move codes, each `(level << 8) | k`. The consumer is at `0x80021ae0`–`0x80021b98`:

```
0x80021ae4  lw    a1, -30852(a0)   ; a1 = the stream cursor, at 0x8006877c
0x80021aec  lh    v1, 2(a1)        ; v1 = the NEXT code (the cursor points at
                                    ;       the last consumed one)
0x80021af0  addiu v0, zero, -1
0x80021af4  beq   v1, v0, 0x80021b5c  ; -1 -> the end of the stream
0x80021af8  addiu v0, a1, 2
0x80021b00  sw    v0, -30852(a0)   ; the cursor advances by two
0x80021b0c  lh    a0, 2(a1)        ; a0 = the code just consumed
0x80021b1c  addiu v0, a0, 255      ; v0 = a0 - (a0 / 256) * 256, the +255 only for a negative code (bgez a0, 0x80021b14)
0x80021b20  sra   v0, v0, 8
0x80021b24  sll   v0, v0, 8
0x80021b28  subu  v0, a0, v0       ; v0 = the code's LOW byte
0x80021b2c  sh    v0, -30912(t0)   ; -> 0x80068740
0x80021b38  bgez  v0, 0x80021b48
0x80021b3c  sra   a1, v0, 8        ; a1 = the code's HIGH byte, the level
0x80021b44  sra   a1, v0, 8
0x80021b48  sll   a1, a1, 2        ; the level << 2
0x80021b4c  andi  v0, v1, -13      ; clear the gate's bits 2 and 3
0x80021b58  or    v0, v0, a1       ; and set the level's bits
```

The code's high byte is the level (it goes into the gate's bits 2–3) and the low byte replaces the counter at `0x80068740`. That counter is the beats remaining: the delay-slot store at `0x80021ac8` decrements it on every beat (it sits in the branch-delay slot of the `bne` at `0x80021ac4`), and the end-of-stream path at `0x80021b68` sets it to `N - phase`, the beats left in the song.

### The low byte is a BEAT count

The counter at `0x80068740` is a countdown in beats to the next bar-group boundary:

- the decrement at `0x80021ac8` is in the branch-delay slot of the `bne` at `0x80021ac4`, so it runs on every beat, not only when the phase is a multiple of four;
- the consumer at `0x80021ae0` is reached only when the counter has expired: the guard at `0x80021ad4` computes `(counter - 1) << 16` and skips the whole block while it is positive;
- the end-of-stream path at `0x80021b68` sets the counter to `N - phase`, and the phase is the beat index, so the counter and that value are the same unit, beats.

A code `(level, k)` means: play at that turn level for k beats, and the low byte resets the countdown to k beats. The values are 8, 16, 32, 64, 72 and 80 beats (2, 4, 8, 16, 18 and 20 bars), which is why they do not fit the bar count by a factor of 8, 4 or 2: the counter is a relative interval between consecutive groups, not a per-bar listing.

The header's packed parameter gives the initial countdown, `(hw[3] & 0xff) + 1` beats. The RAM confirms it: stage 2's `hw[3]` is `0x40`, and the RAM holds `0x80068740` = 65 = `0x40 + 1`. The end marker is reached at beat `(hw[3] & 0xff) + 1 + Σk`: on most charts the codes end 7..127 beats before N (chart 0: 129 of 256), where the end marker's countdown `N - counter` covers the rest; on charts 1, 3, 13 and 15 they reach N + 1 (never read: the song-end bit `0x40` comes at beat N), on charts 4 and 16 (N = 192) 161.

The high byte is the turn ("The stream's level is whose turn it is" below), not a chart row. It goes into the gate's bits 2–3, and the reader at `0x80018a1c` compares them against a saved copy to detect a change. The chart's row comes from `0x80068750`, a different variable, and the cursor from `0x80068763`.

## `cd_volume` is set at song start (not a tempo)

`0x800253d0` (disasm `0x800253d0-0x800254a8`) sets `cd_volume` (`0x80097a9a`), the CD/XA volume, before it reads the chart stream: `saved = u8[0x8006876e]`; with `alt_song_flag` set `cd_volume = c × saved / 127` (`c` = `0xcd` for stage 9, `0xd2` for stage 11, else `0xe6`) and the chart becomes `stage + 12`; otherwise `cd_volume = saved × 225 / 127`. The magic `0x81020409` is an exact /127. `0x8003cd18` scales `cd_volume` by the remaining fade fraction and `0x8003cb14` hands the result to CdMix. It is a volume, not a pitch divisor or a tempo; the chart's tempo is the stream header's `M/N`.

## The chart row's writers

| Address | What |
|---|---|
| `0x8001f170`–`0x8001f1a0` (`mode13_init`) | `0x8006876d = 0` (`0x8001f17c`); `v = rand()` (`0x80050250`); `0x80068750 = v - ((v >> 2) << 2)` with the signed fix-up (`+3` before the shift when negative): the row is `rand() mod 4`, 0..3, not derived from the stream's level byte |
| `0x8001d1cc`–`0x8001d1d4` (`mode7_init`) | `0x80068750 = u8[0x800684a0]`, the round counter |
| `0x8001d1d8`–`0x8001d224` (`mode7_init`) | `s0 = (s8)table[row * 12]` (table `0x80054ce8`); then loop `v = rand() mod 10` (the `0x66666667` magic-number divide) until `v != s0`; `0x80068770 = v`: a random 0..9 pick that must differ from the row's first byte |

Both writers are init handlers in the 32-entry mode table at `0x80051c48` (`decomp/b_8001be08.md`): `mode7_init` `0x8001d14c` (update `0x8001d280`) and `mode13_init` `0x8001f15c` (update `0x8001f260`). `mode7_init` does `u16[0x800684a0] += 1`, wraps it to 0 at >= 4, sets `0x800615b8 = 0`, `clock_mode (0x80067400) = 2`, `active_player (0x80068782) = 0`, copies `cd_volume` (`0x80097a9a`) to `tempo_byte_saved` (`0x8006876e`), then `0x80068750 = u8[0x800684a0]`: in mode 7 the row is a round counter 0,1,2,3,0,… that advances once per entry; `mode13_init` draws it with `rand() mod 4`. The 0..9 pick into `0x80068770` (≠ `table[row*12]`) follows in mode 7 only. The table has 4 rows (`0x80054ce8`–`0x80054d17`); the bytes after it belong to the armed-miss filler-clip table `0x80054d18`. The stream's high byte is not a writer.

The cursor (`0x80068763`; disasm of `mode13_exit` `0x8001f8b4`–`0x8001fa68`; the role is inferred) is reset to 0 by `mode13_init` (`0x8001f1a8`) and `mode7_init` (`0x8001d1c0`). It has exactly one incrementing writer, `0x8001f940` in `mode13_exit` (run when `mode_stage == 2`), which steps it when bit `0x200` (`PF_AHEAD`) of the active player's flag halfword `u16[0x800687b0 + p*20 + 6]` (`p = s8[0x80068782]`) is set. So the cursor steps on the result of the score comparison, not on a beat tick. A signed accumulator `0x80068751` (`ai_counter`) is adjusted by a 10-entry jump table at `0x8001024c` indexed by `cursor - 2`: cursor 2 → +5, 3 → −4, 4 → +7, 5 → −5, 6..10 → 0, 11 → +7. At cursor >= 12 (`slti v0,v0,0xc` at `0x8001f9f4`) the section ends: `cd_volume ← tempo_byte_saved`, `mode_record_clear` (`0x800212ac`) runs, `scene_arg_a (0x800693c8) = 0x1b`, `scene_arg_b (0x800693cc) = 5`, `mode_index = 0x1f`. So a row's 12 bytes are consumed one per cursor step, 12 steps per section, then the mode re-enters. `0x80068751` is the AI aggression counter read by `ai_decide_move`; nothing reads it as a chart row.

What sets `PF_AHEAD` (`dancer_state_machine` state 0, `0x8001fb98`–`0x8001fc70`; the meaning is inferred): the function switches on the state halfword (101 table entries, 13 handled: 0-3, 0xa-0xf, 0x14-0x16; the rest return). State 0 calls `clip_advance` (`0x800300d0`) and tests bit 0 of its result, so the comparison runs when a dancer's clip finishes, for each player p (`o = (p+1) & 1`, `w[p] = s32[0x80068798 + p*4]`): if `w[o] < w[p]` it ORs `0x200` into `u16[0x800687b0 + p*20 + 6]`; if `w[p] == w[o]` it ORs `0x200` into the flags of player `(active_player + 1) % 2` (tie: the active player does not step). `mode13_exit` then advances the cursor only when the active player's flag has `0x200`. The other setter, `0x80021414`, lies inside `mode13_skip_check` (`0x80021390`, called from `mode13_run`). See `decomp/b_8001be08.md`.

## The stream's level is whose turn it is

The per-beat handler (`0x80021a90`–`0x80021b98`) maintains the gate word `0x8006875c`: bit `0x1` every beat, bit `0x10` on every 4th phase (`phase & 3 == 0`, `0x80021acc`), and when the countdown `0x80068740` expires it reads the next stream code `c` from the cursor `0x8006877c`: `-1` ends the stream (gate `|= 0x20`, bits `0xc` cleared), otherwise gate `|= 0x20`, countdown `= c & 0xff`, and `gate = (gate & ~0xc) | ((c >> 8) << 2)` (`0x80021b30`–`0x80021b58`). So bits 2–3 hold the code's high byte (0, 1 or 2) and bit `0x20` pulses on each code boundary, the end marker's included: the closing free section starts as any other, with every combo and chain dropped (a real player 1's combo 3 and chain flag `0x20` after its last solo are cleared at the marker's beat). Engine: `chart.c` `bust_chart_stream.edge`.

The level is read back as `(gate >> 2) & 3` at eight sites: `0x800217c4` (in `0x8002171c`: on the code edge `0x20` with level 1 or 2 it compares the turn player's score `0x80068798[level - 1]` with the other's and calls `rise(0x14, 0x14)` when the turn player leads, else `fall(0x14, 7)`), `0x80018a1c`, `0x80020b08`, `0x80021de8`, `0x80022160`, `0x800231b8`, `0x80023260`, `0x80023394` (the table below). The handler roles are inferred from the read-back.

### The two turn handlers

The clearest read-back is `0x80020b08`–`0x80020b34`: for player index `s0` it computes `lvl = (gate >> 2) & 3` and branches `if (s0 + 1 == lvl) jal 0x80022958 else jal 0x80022204`. So level 1 selects player 0's handler, level 2 selects player 1's, and the other player gets the other handler. `0x80018a1c` compares the level with the previous value held in `0x800613a8` (a UI/state change when the turn switches); `0x800231b8` takes a separate path for level 0.

The stream shapes (every chart opens with the header's free section, `(hw[3] & 0xff) + 1` beats at level 0; after it the codes alternate the two players, `1/k 2/k`, most charts with one level-0 block between, and end on a player code) show that the level is the turn: 1 = player 1 acts, 2 = player 2 acts, 0 = a free section where neither is the active player. The "level" in the chart table lookup `chart[row*12 + cursor]` is not this value, and the stream's level is not a difficulty. The two handlers are `.claude/docs/decomp/c_80022958.md` (`0x80022958`, the turn's player) and `.claude/docs/decomp/b_8001be08.md` (`0x80022204`, the other).

### Level 0 at the eight read-back sites

| site | function | level 0 (free section) | level p+1 (own turn) / other |
|---|---|---|---|
| `0x800217c4` | `0x8002171c` | — | on the code edge `0x20` with level 1 or 2: `rise(0x14, 0x14)` when the turn player's score `0x80068798[level - 1]` leads the other's, else `fall(0x14, 7)` |
| `0x80018a1c` | camera director (`decomp/a_800156c4_camera.c`) | on a change of the level (against `0x800613a8`, the previous gate) to 0: `0x800185bc(1, 0, -1)`, the follow camera restarts | 1 / 2: a random cut of the generic table for the turn's player (`mechanics/Camera.md`) |
| `0x80020b08` | `cpu_player_update` `0x80020890` | the CPU picks with `ai_decide_move` (`mechanics/AI.md`); the result goes to `score_move_result` `0x80022204` | own turn: `ai_continue_move`, then `score_active_turn` `0x80022958`; the other player's turn: code `-1`, no miss penalty |
| `0x80021de8` | `human_player_update` `0x80021d40` | the pad is matched against the free-section record `u8 *[14]` at `0x80056cf4` (per move set) | own turn: `PF_STEAL_PENDING` cleared, the turn record `0x80056d2c`; the other's turn: no input handled |
| `0x80022160` | `human_player_update` (dispatch) | `score_move_result` for both players | own turn: `score_active_turn` (+ `special_move_voice` on the code edge `0x20`) |
| `0x800231b8` | `hud_player` `0x8002313c` | the stock icons follow the beat (`hud_stock_icons(.., highlight 0)`) | stock icons pinned to frame 0 on CLUT row 13 (`highlight 1`) on either player's turn |
| `0x80023260` | `hud_player` | with the prompts on (`0x80068768`): the row of the move the player is on (`move_row_index(last_move)`, `0x80056760 + idx*8`; the dummy `0x80055a98` when unknown) and, when `PlayerState` level reaches the move's requirement and `last_move <= 0x15`, the next row below | nothing at this site |
| `0x80023394` | `hud_player` | — | own turn: the chain-start prompts (move-set entries 8 and 4) or the chain's next step |

So in a free section neither player is "active": both run the non-active handler `score_move_result`, both read the free-section pad record, the camera follows, and the HUD shows each player's own move row instead of the turn's chain.

### The dancer command's last two arguments

`dancer_cmd(ctrl, start, move, cap, duration)` `0x80030160` → `dancer_ctrl_tick` `0x800319c8` (disasm `0x80032140`–`0x80032174`, `0x80031ff4`–`0x80032040`):

- The fourth argument (called the "mask" in `decomp/c_80022958.md`) is a cap on the crossfade weight: `A_BLEND (+0x43ea) = min(blend, cap)`, and `pose_sample` blends the sampled pose with the previous output by that weight (`+0x32d4`). `0x1000` = no cap; `0x100` (`PF_HOLD_CLIP`, the idle command after an armed miss) moves the pose 1/16 of the way a frame toward the clip, so the dancer lags and holds; `0x200` (the armed-miss filler clip `s8[0x80054d18 + rand()%8 + moveset*8]`) 1/8. The finale's `0x2e9` is that command's duration, its cap is `0x1000` (the decomp's comment at `dancer_cmd` lists it as a cap).
- The fifth is the ticks the clip should last: `> 0` fits the rate to the clip's sync points (`dancer_rate_fit` `0x800318e4`, `rate = ((target - last) << 12) / ticks << 16`, 4.28 frames per tick, re-fitted at each sync point); `<= 0` is a direct rate `-duration * 6 / 5` (PAL; NTSC `-duration`), the callers' `0xf8000000` = 0.6 frames a tick, the clip's natural speed. The tick offsets the turn handlers pass (`beat_times[beat_counter + 3|7|0xf] - clock_snapshot + 5`) make a move end on the beat 4, 8 or 16 beats ahead (`decomp/c_80022958.md`).

Engine: the blend with the previous output is once a game frame, so every call within a game frame (ticks 2k, 2k + 1) blends against the output the previous game frame left (`scene.h` `blend_clock`, `rot_base`; set by `bust_setup_pose_dancers` for the dancers and their companions). If each drawn frame blended into the last call's output, at 144 Hz an armed miss's cap `0x200` would move the pose about 54 % a game frame toward the miss clip instead of 12.5 % (1 - (7/8)^5.76), and every crossfade would run faster the same way. `tests/test_pose_blend.c`: FRIE under a `0x200` crossfade posed once a game frame, at every tick and six times a tick holds the same pose after each of 24 game frames (worst 0.002 in a matrix entry). The smooth presets (all but the PS1 ones) blend once a tick instead, at the weight `1 - sqrt(1 - w)`, so two ticks converge as the original's game frame without its 25 Hz steps (`blend_per_tick`); PS1 (ORIGINAL) and PS1 (CUSTOM) keep the game frame.

## RAM oracles (frozen battle: FRIE against FRIE, stage id 2)

`0x800687a4` = 87 = `(bt[4]-bt[3])/2 + (bt[3]-bt[0])` for stage 2's header (`pad_match_param`); `0x80068754/55` = `0, 1` (both dancers move set 2, so the opponent wears costume B); `0x80068751` = `0x32` = `0x80068758` (difficulty 2's seed); `0x80068750` = 1 (`mode13_init`'s draw), cursor `0x80068763` = 0, `0x80054ce8[1*12+0]` = 2 = `0x80068752`; `0x80068762` = 2, `0x800684a0` = 0 (the captures sit right after the mode-13 init, no step taken); PlayerState (`+0xa` = 4, `+0xe` = 2 for both players). `engine/tests/test_battle_oracle.c`, `test_ladder.c`.

## Press timing

The engine's beat against its song: the engine's onsets fall 20 ms (150..2000 Hz flux) to 26 ms (the kick band, 20..150 Hz) before the decoded song's beat grid (`--music 10 --music-wav`, period M/N ticks at 49.7468 Hz, the phase with the most onset strength); the 2..16 kHz band locks half a beat off (hi-hats). So the beat clock is not late against the music; what is heard comes later still by the audio device's buffer. Not known: the original's own gap between `music_clock = 0` (when the XA position first moves, `battle_phase_open_music` `0x80021954`) and its first heard sample; a gap there would move the original's onsets against its audio, and the engine's music starts at tick 0.

The original's press window runs from 4 ticks before the onset to 5 after ("the confirm" in `engine/TESTING.md`'s analysis); where the confirm's instant is an odd clock the pulse, and the window with it, comes a tick later ("The confirm gate").

PRESS TIMING (GAME page, INPUT; `press_early` in the settings file, 0..5): the face scan starts that many history entries back (`bust_battle_ctx.pad_scan_skip`, `turn.c`; the sequence matcher's window grows by as many), so the window runs from `4 + k` ticks before the onset to `5 - k` after. ORIGINAL (0) is the default. Practice's window bar moves with it. `tests/test_scoring.c`: a press 11 samples before the confirm misses at 0 and scores at 2.
