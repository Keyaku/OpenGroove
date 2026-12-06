# Enthusiasm gauge and attack damage

How the enthusiasm gauge moves: the self-miss deduction, the increase on a scored move, the attack steal, the level table and the song-end comparison. Reverse-engineered from the EU executable (`SCES_013.13`); addresses are virtual.

## The gauge and its routines

- Runtime state: the gauge of player 1 lives at `0x80068790`, player 2's at `0x80068794` (0 to 100, i.e. a percentage). The gauge is 8.8 fixed-point: a complete miss subtracts `0x300` = 768 = `3.0 × 256`, so the stored gauge is `×256`, displayed `/256` (the scale is inferred from that constant and the 0 to 100 display range). `0x800687b0` (stride `0x14`) is the per-player flag/state block ("Landed-attack steal"), not a scalar multiplier.
- Self-miss deduction: the block `0x80022080`–`0x80022158` of `human_player_update` `0x80021d40` (the `-0x300` is the `addiu` at `0x80022154`, stored at `0x80022158`); `cpu_player_update` has the same block at `0x80020a74`–`0x80020b00`. It branches on per-player flag `0x800` (struct `+6`, base `0x800687b0`); the bit means "a move was armed for the bar", not a press-timing classification (next section).
- Increase: the store at `0x800225d0` inside the move-result handler `0x80022204`. It reads `s16 enth` at `0x80056754 + 8*code` (offset +0; disasm `0x80022598`; the score uses `+2`, `Scoring.md`) and adds `(enth << 8) * (1 + (s2 >> 1))` to the gauge, `s2 = max(combo, 1)` (`Scoring.md`).
- The level model is visible in the EXE's UI strings: `LEVEL`, `LEVEL UP!`, `MAX LEVEL!`, `SELECT START LEVEL` (offsets in `formats/Containers.md`); `MAX LEVEL!` corroborates the 7-level cap.
- The reactions are sound cues (the announcer bank's `0x10..0x1e` lines, `Cues.md`), not animations, so they have no `VIEW.DBI` names; the names belong to the dancers' clips (`formats/Animations.md` "Clip names": `HIT1..3` = state ids 120..122, `CAUGHT` 124, `DOWN*` 130..135, `FEVER*` 160 / 161), which the attack path plays through `dancer_cmd`.

## Self-miss penalty

The deduction block `0x80022080`–`0x80022158` of `human_player_update` reads the per-player flag halfword at struct `+6` (base `0x800687b0`, stride `0x14`) and branches on bit `0x800`:

```
flag = lhu [0x800687b0 + 0x14*player + 6]
if (flag & 0x800) == 0:                       ; nothing armed → flat miss
    gauge[player] -= 0x300                     ; -3.0 in 8.8 fixed
else:                                          ; a move was armed → "near-hit"
    gauge[player] -= gauge[player] / 5         ; ×4/5, via signed magic 0x66666667 (mfhi>>1)
    if (flag & 0x80) == 0 and rand() % 3 == 0: ; rand() = 0x80050250 (PRNG, ~68 callers)
        schedule_reaction(0x15)                ; 0x800261c4, phase-tied effect/voice id 21
```

So the deduction is `gauge×4/5` (lose 20%) on an armed miss and the flat `-3.0` on an idle miss. The armed-miss path also has a 1-in-3 random reaction (gated on flag bit `0x80` being clear), a cosmetic/voice trigger, not a gauge change.

What bit `0x800` is: "a move is armed/scheduled for this player this bar", not "the player pressed slightly off-beat". Both setters show this: `0x80021fa8` sets it when one of the last `pad_scan_frames` (`0x800687a1`) pad-history entries has a face button rising edge (`+2 & 0xf0`), and `0x80020da4` sets it when the CPU, its combo at the cap `cnt/10 + 1`, plays nothing (two times in three): an armed miss, so `cpu_player_update` takes the -20% deduction. Neither is a press-time comparison. Bit `0x800` of the global gate bitfield `0x8006875c`, set at `0x800207d8` alongside a `-50` counter at `0x800674f8`, is an unrelated flag (see "Gate bit `0x800` and the `-50` counter").

The two tiers are "missed an expected/armed move" (−20%) vs "idle miss, nothing scheduled" (−3). The on-time accept itself is the gate at `0x80021cb8` (`Timing.md`); there is no early/late sub-beat grace band feeding this split.

## Directional-input matching path

A correct directional match skips the entire deduction; entering the move's directional inputs matters, not only the gate-time confirm.

Everything above (the `0x800` branch, the `−20%` / `−3` split) lives in the per-player bar-evaluation routine `0x80021d40` (called per player from the promote/steal chain). When the confirm gate (`0x8006875c` bit `0x2`) fires, the routine runs an input-matching loop at `0x80021f84` before reaching the deduction:

```
for each pad-history entry i of the player (buffer 0x80068840 + 0x4B0*player, entry at + 8*i, count = lb 0x800687a1):
    if (entry.[+2] & 0xf0):                      ; a face button rising edge this bar
        flag[player] |= 0x800                    ; 0x80021fa8 — ARM here, input-driven
        store abs(i - 5) at +0xc
        s2 = pad_matcher(ring, lists, s32 [0x800687a4])   ; 0x8002a118 → comparator 0x8002a20c
        break                                    ; lists = u32 [0x80056cf4 + 4*moveset] (free section) or [0x80056d2c + 4*moveset] (own turn); the entry's held word goes to 0x800691a4 first
...
if a steal is pending (0x10) and s2 != 0xaa:  s2 = -1   ; 0x80022060, so the deduction runs
if s2 != -1:  goto 0x80022160                    ; A MOVE MATCHED (no steal pending, or s2 == 0xaa) → skip the deduction
else:         fall into 0x80022084 penalty selection (the 0x800 split above)
```

The discriminator `s2` is the return of the move matcher `0x8002a118`:

- `0x8002a118` takes the player's ring, the move set's `MoveRecord *[10]` list table and the look-back count; slot `i` is searched when `(byte 0x800691a4 >> 4) & u8 [0x80055024 + i]` (the face buttons held at the entry with the press: triangle 1, circle 2, cross 4, square 8). It loops up to 10 slots of that mask table; on a mask hit it walks the candidate moves (`s0 += 8`), calling the comparator on each. It returns the matched move's id/score field (`lw 4(s0)`) on success, or `-1` if no candidate matches.
- `0x8002a20c` is the step-sequence comparator. It walks the move's step record (`0xff` terminator) over the last `a2` ring entries, comparing each step with the entry's held d-pad (`held >> 8 & 0xf0`) or face (`held >> 4 & 0xf`) group on a frame where that group changed (`rise | fall`); the entry's halfwords `+0`/`+2`/`+4` are held/rise/fall (`0x8002a244`–`0x8002a2ac`, `.claude/docs/decomp/d_80029fb0.md` "Pad"). It returns `0` on match, `-1` otherwise.

Three outcomes at the confirm gate, all input-driven, no timing band:

| Player did this bar | matcher `s2` | flag `0x800` | enthusiasm result |
|---|---|---|---|
| entered a move's full correct sequence | `!= -1` | (set) | no penalty, scored via the normal accept path |
| entered partial/wrong inputs (engaged) | `-1` | set (loop armed it) | `gauge × 4/5` (−20%) + 1-in-3 reaction `0x15` |
| entered nothing (idle) | `-1` | clear (loop never armed) | flat `−3.0` (`0x300`) |

So flag `0x800` is input-engagement for the human player: it is set inside this loop the moment a move-input slot is active (for the CPU, `0x80020da4` sets it in a free section when it chooses to play nothing at its combo cap); for a human the trigger is "you started entering a move's inputs this bar". The tiering is correct-match / partial-engaged / idle, decided by directional-input correctness at the confirm gate.

Id `0x16` (22) is queued at `0x8002204c`/`0x80022074` on the turn/attack path (flag `0x10`, when `s2 != 0xaa`), distinct from the `0x15` armed-miss cue. It sets flag `0x80`, takes one off the countdown at `+0xa` and voids the code, so the deduction follows.

## Reaction-cue system (the "More rhythm!" narrator)

Reactions are dispatched through a single pending-reaction-id slot at `0x8006849a` (halfword, `0xffff` = none):

- set: `0x800261c4(id)` is a three-instruction leaf (`lui; jr ra; sh a0, -0x7b66(v0)`, the store in the delay slot) that writes `id` to `0x8006849a`.
- reset: `0x8002568c` clears it at song init.
- dispatch: `0x8002613c` runs per frame; if the slot `!= 0xffff` and `phase % 4 == 2` (`0x80068498`), it calls `0x80035060(0x17, id, -1, -1)` and clears the slot. `0x80035060` is `sfx_play_slot(slot, cue, volL, volR, pitch)`: `0x17` is the voice slot 23 (the one slot `sfx_play` never hands out), the table is the SFX entry table `0x80087668` (12-byte stride `{s16 vab, s16 prog, u16 cue, u16 params, u32 extra}`, match on the u16 cue at `+4`), and the id is a sound cue played through the VAB layer (`Cues.md`).

A "reaction" is a sound cue keyed by id. Id `0x15` (21) is the narrator's "More rhythm!" cue (heard in play).

The cue is conditional, not per-fail. On a normal self-miss a reaction id is queued only on the armed-miss path and only when `rand() % 3 == 0` (`0x80022130 → 0x800261c4(0x15)`). An idle miss (nothing scheduled, the flat `-3`) queues no reaction at all. A separate id `0x16` (22) is queued on the attack path (flag bit `0x10`, `0x80022074`), not on normal fails.

The per-character miss animation exists outside the reaction system (`decomp/c_80022958.md` `score_active_turn` part 2 and `score_move_result`). On the confirm pulse after an armed miss (`PF_MOVE_ARMED`, code `-1`) the turn handlers set `PF_HOLD_CLIP` and play `dancer_cmd(d, 1, s8[0x80054d18 + moveset * 8 + rand() % 8], 0x200, tick)`: one of eight letter moves per move set (rows 12 and 13 equal rows 5 and 3), with the crossfade capped at `0x200` (the pose drifts 1/8 a frame toward it) and the clip's voice events muted by `PF_HOLD_CLIP`; the following idle commands use cap `0x100`. An idle miss (nothing armed) plays the plain idle. Engine: `BUST_ADDR_IDLE_ANIM`, the dancers' `miss clips` in the rule tables.

## Landed-attack steal

The attack-resolution transfer routine is at `0x80021858`. It is the per-frame "resolve pending attacks" step, called from three sites (`0x8001d714`, `0x8001f55c`, `0x800216cc`), one per battle mode's run (disasm): `mode7_update` `0x8001d280` (the attract demo, both players `cpu_player_update`), `mode13_run` `0x8001f318` (the ladder) and `mode17_run` `0x80021574` (versus). Each calls it once a frame after the promote `0x8002171c` and both players' updates (the ladder: promote `0x8001f524`, `human_player_update(active)` `0x8001f530`, `cpu_player_update(other)` `0x8001f554`) and before the HUD `0x800230e0`. The struct fields this section names `+0xa` / `+0x12` (and player 2's `+0x1e` / `+0x26`, stride `0x14`) are `PlayerState.countdown` and `PlayerState.attack_param` (`decomp/types.h`): the wind-up count (3 at an attack, one off per confirm gate under `PF_WINDUP`) and the attacker's move-set index, which picks the attack's clip from `0x80054fcc`.

Two gauges, adjacent words: the transfer reads/writes a pair of u32 gauges, player 1 at `0x80068790`, player 2 at `0x80068794`. The transfer is zero-sum: the same amount is subtracted from one gauge and added to the other (`subu` / `addu` of identical `a2`), once per player slot:

```
0x80021880  block A (idx 0): P1 -= amt;  P2 += amt   ; amt = helper(0)
0x800218ac  block B (idx 1): P2 -= amt;  P1 += amt   ; amt = helper(1)
```

Amount = 80% of the flagged player's current enthusiasm. Helper `0x800218e8(idx)` checks the player's per-slot flags struct (base `0x800687b0`, stride `0x14`, halfword at `+6`, bit `0x10` = "attack pending"). If clear, it returns 0. If set, it clears the bit and returns `floor(gauge[idx] × 0.8)`, computed as `(gauge << 2)` divided by 5 via the signed magic constant `0x66666667` (`mult` → `mfhi` → `sra 1`), i.e. net `×4/5`. Checked numerically: gauge `100 → 80`, `75 → 60`, `50 → 40`.

A landed attack therefore transfers 80% of the flagged player's current enthusiasm to the opponent (zero-sum steal), not a fixed constant. The flag is set elsewhere in the resolution logic (`ori …,0x10` → `sh …,6` at `0x800217b0`, gated on bit `0x8` of the partner flag word at `+0x1a`). The transfer debits the flagged slot, so the flagged player is the victim (loses). The proportion is 80%.

The flags struct stride `0x14` with two slots (`+6` for P1, `+0x1a` for P2) is the `0x800687b0` per-player flag/state block.

## Two-phase resolution (queue → steal)

Inferred (from the code path): the flag word at struct `+6` (P1) / `+0x1a` (P2) carries two bits, `0x8` = attack queued and `0x10` = steal pending. A promote routine at `0x8002171c`, gated on the global beat/confirm flag `0x8006875c` bit `0x2` (the same gate the self-miss deduction checks; the pulse comes once a bar), first snapshots both players' `+0xa`/`+0x12` (`0x8002173c`–`0x800217bc`), then runs per slot: if a player's `0x8` is set it clears it, sets `0x10` on the other player and copies the attacker's `+0xa`/`+0x12` (P1: `+0xa`, `+0x12`; P2: `+0x1e`, `+0x26`) into the other player's. The transfer routine `0x80021858` then consumes `0x10` and performs the 80% steal. So a landed attack resolves over two confirm pulses: queued at one, stolen at the next.

## Where the attack queue (`0x8`) is set, and the full pipeline

The queue bit `0x8` is set by the move-result handler `0x80022204` (called with `a0` = player, `a1` = the confirmed move id, every frame, the code being -1 off the confirm pulse; three callers: `0x80020b34` in `cpu_player_update`, `0x800221a8` in `human_player_update` and `0x800332bc` in practice mode's `turn_beat_handler` `0x80032fdc`). The handler classifies the landed move's id by bucket and, for an attack-class move, commits the queue at `0x800222f0`:

```
flags = lhu [struct+6]
if (flags & 0x81) != 0:  return -1            ; 0x80022248 — bail if 0x80 (steal stun) or 0x1 set
bucket = (move_id / 10) * 10                   ; magic-div, 0x80022260+
if bucket == 0x6e (110):                       ; attack-class
    if [struct+0xe] < (move_id-110+1):  bail    ; per-move use/count guard
    if ([0x80068740] + 3) < 8:                  ; fewer than 5 beats left in the stream code → don't queue
        player_reset (0x800221c8); flags |= 0x900 (bits 0x800|0x100); code = -1; return
    [struct+0xe] = count
    flags |= 0xc        ; ← SET 0x8 (queue) + 0x4, at 0x800222f0
    [struct+0xa] = 3    ; windup countdown (3 gates)
    [struct+0x12] = moveset_index[player]  ; lhu [0x80068770 + player*4]
elif move_id == 0xaa:  flags |= 0x4             ; the code that cancels a pending steal (sets 0x4 only)
else:  jal 0x800244c8 (other handler)
```

So `0x8` is set the moment an attack-type move is successfully confirmed at the gate, carrying a windup countdown (`+0xa = 3`) and the attack parameter (`+0x12`, the attacker's move-set index). The `0x80` guard voids the moves of a player hit by a steal for the countdown's remaining confirm pulses; the `[0x80068740]+3 < 8` guard suppresses queuing when fewer than 5 beats are left in the stream code (and instead raises bits `0x800|0x100`).

Full attack pipeline, per confirm gate (caller `0x800216b4`): `promote 0x8002171c → bareval 0x80021d40 (P0) → bareval (P1) → steal 0x80021858`, in that order. Combined with the setter:

1. Land (gate N): `0x80022204` sets the attacker's `0x8` and the windup `+0xa=3`.
2. Promote (a later gate): `0x8002171c` clears the attacker's `0x8`, sets the victim's `0x10` (steal-pending), copies params across.
3. Steal (same gate, after bareval): unless the victim played `0xaa` at that pulse (the victim's update clears `0x10`, `0x80022050`; CPU `0x80020a48`), or the turn is the human victim's own (`human_player_update` clears `0x10` every frame, `0x80021e1c`), `0x80021858` consumes its `0x10` and moves 80% of its gauge to the attacker.

## Do the self-miss deduction and the 80% steal stack in the same bar?

Yes. The per-gate order `promote → bareval(P0) → bareval(P1) → steal` puts the self-miss deduction inside `bareval` (`0x80022080`+), which runs before `steal` (`0x80021858`), both writing the same gauge word (`0x80068790`/`0x80068794`). A player who in the same bar both self-misses their own move and is the steal victim takes both hits, sequentially: the deduction (`×4/5` or flat `−3`) is applied first, then the steal computes its 80% on the already-reduced gauge. They are independent code paths gated by different flags (self-miss by the matcher result + `0x800`; steal by `0x10`), so nothing prevents co-occurrence.

## Gate bit `0x800` and the `-50` counter `0x800674f8`

The `0x800207d8` write that sets gate bit `0x800` sits in a per-player loop (`0x80020740`–`0x80020878`). It is state `0x15` of `dancer_state_machine` (disasm `0x8002077c`–`0x80020818` read with `decomp/b_8001be08.md` "dancer_state_machine"): the continue countdown of the player behind at a ladder round's end. The loop reads a halfword at `+2` of the pad-ring entry and branches on two of its bits:

```
flags2 = lhu [pstruct + 2]                       ; 0x80020790
if flags2 & 0x40:                                ; 0x80020798   (Cross)
    [0x800674f8] -= 0x32                          ; 0x800207ac  ── mode_step -= 50
if flags2 & 0x800:                                ; 0x800207bc   (Start)
    [0x800674f4] = 2                              ; 0x800207d4  ── mode_stage = 2
    [0x8006875c] |= 0x800                         ; 0x800207d8  ── global gate bit 0x800
    if [0x800674f8] < 0:                          ; 0x800207e8 bgez
        [0x800674f8] = 0x64 (100)                 ; reset to 100
        [pstruct2 + 8] += 1                       ; 0x80020818 sh — the machine's state, 0x15 → 0x16
                                                  ;   (struct 0x800687b0, stride 0x14)
```

`0x800674f8` is `mode_step` (499 down, one a game frame, i.e. every second vblank: 1000 vblanks in all, the 100-step tail 200; measured on the real Japanese game, `decomp/japan.md` "The round"), `0x800674f4` is `mode_stage`, and `+8` is the machine's state (the `chain_state` union), so `+8 += 1` is the step to state `0x16` (the 100-frame tail). The pad word is the active player's live pad state `0x800687e8 + active_player * 8` (`+2` the rising edges), not a history-ring entry: Cross takes 50 off the count, Start ends the stage at once with gate `0x800`, which `mode13_exit` takes as the retry (the continue); a count below 0 resets `mode_step` to 100 for the tail. After `+8 += 1` the branch returns (`0x80020878`); the next state (`0x8002081c`) calls `dancer_cmd(d, 0, 0, 0x1000, 0)` and `hud_banner_a` `0x80026e08`, takes one off `mode_step`, and below 0 sets `mode_stage = 2` and calls `0x8003ca3c` (`0x80020850`–`0x80020874`). The continue countdown as a whole is in `Runs.md` "The continue countdown".

### Source of the `+2` bits: raw pad-button edges

The halfword the loop reads is not a field of the `0x800687b0` player struct: the address math at `0x8002077c`–`0x80020790` is `base 0x800687e8 + (byte 0x80068782 << 3) + 2`, the active player's entry of the pad template the main loop fills once a game frame (`pad_sample(0x800687e8)` at `0x8001da94`), not an entry of the vblank-filled buffer family (live template `0x800691b0`, ring base `0x80068840`) that the human move-match loop walks (`0x80021f5c`, player stride `0x4B0`, slot ×8, count `0x800687a1`) and what the turn state machine reads (`0x800331b8`); the cursor `0x800691a0` wraps at 150.

The ring is filled every vblank by the pad normalizer `0x80029fb0` (`pad_sample`, `.claude/docs/decomp/d_80029fb0.md`), called from the frame-tick callback `0x8001dda8` (the same callback that bumps frame counter `0x80097ac0`) just before the ring push `0x8002a060`. It reads the raw SIO pad receive buffer (`0x800687f8`, stride `0x22` = 34 bytes/pad; type byte `0x41` = digital pad, `0xff` = no pad), builds the pressed word `~((byte2 << 8) | byte3)` (PSX buttons are active-low), then edge-detects against the previous frame. Each 8-byte ring/template entry:

| off | meaning |
|---|---|
| `+0` | held mask (buttons currently down) |
| **`+2`** | **rising edge: buttons just pressed this frame** (`pressed & (pressed ^ prev)`, `0x8002a03c`/`0x8002a044`) |
| `+4` | falling edge: buttons just released (`0x8002a048`) |
| `+6` | held mask copy (prev for next frame's edge calc) |

Button masks: Up 0x1000, Right 0x2000, Down 0x4000, Left 0x8000, Select 0x100, Start 0x800, L2 0x1, R2 0x2, L1 0x4, R1 0x8, △ 0x10, ○ 0x20, ✕ 0x40, □ 0x80. So `+2 & 0xf0` = a face button was just pressed (the match loop's armed test, `0x80021f8c`, `0x800331e0`, and the gate for the player-struct `+6` ARM bit `0x800`), `+2 & 0x40` = Cross (`0x800674f8 -= 50`) and `+2 & 0x800` = Start (gate `0x8006875c |= 0x800`, `0x800674f4 = 2`). The bits are the controller state itself; there is no separate gameplay action that raises them.

The `0x900` end-of-bar flag is unrelated to these pad bits: it is a composite gate flag (`0x800 | 0x100`) raised on the player-struct `+6` word by the move-result handler's block/forfeit path (`0x800222d4` / `0x80022404`); see "Pre-solo / pre-round-end type-8 block". It marks "bar closed, skip score+enth".

## Enthusiasm → player level table

Per frame, the per-player update (`0x800208f8`–`0x8002099c`) maps the enthusiasm gauge to a discrete player level (0–6, i.e. levels 1–7) by walking a 7-entry threshold table `0x80054f80` (halfwords, 8.8 fixed) top-down and taking the highest tier whose threshold the gauge meets:

| level (0-based) | threshold (8.8) | enthusiasm |
|---|---|---|
| 0 | 0 | 0.0 |
| 1 | 2560 | 10.0 |
| 2 | 5120 | 20.0 |
| 3 | 8960 | 35.0 |
| 4 | 12800 | 50.0 |
| 5 | 20480 | 80.0 |
| 6 | 25600 | **100.0 (cap)** |

The gauge is kept within 0..100.0 by the HUD: `hud_player` (`0x8002313c`, both players every game frame of the play, `hud_frame` `0x800230e0`) clamps the word to `0..0x6400` before it draws. An idle miss's `-0x300` at an empty gauge therefore leaves it at 0: a real player 1 that enters nothing for the first two bars has gauge 0 and reaches level 1 with its fifth move, as one that started at 0. Practice (mode 22) draws its own HUD and has no clamp. Engine: `battle.c` (after the turn handlers); without the floor the gauge ran into debt, the level came bars late and level-gated moves entered on time were rejected (`tests/test_play_oracle.c`). There is no depletion-KO. The gauge drives the dancer's level (animation richness + scoring), not a life bar. Loop: `a3 = 0x80054f80`; from `tier = 6` down, `slt(gauge, table[tier])`, and the first tier where gauge `>=` threshold wins. The result is stored to the per-player struct `+0x10` (`sh a0, 0x10(struct)` at `0x8002099c`, `struct = 0x800687b0 + p*0x14`).

### The level halfword at struct `+0x10`

`+0x10` is the dancer level in every mode; it is not a union with a beat counter. The battle modes' updates derive it from the gauge each frame. Practice (mode 22, which never runs those updates) sets it and raises it by level-ups: `0x80033044` clamps the level to 8 and `0x80034084` is the start-level select storing it. The number beside `REST BEATS` is `beat_total - beat_counter`, not this halfword (`Timing.md` "Beat counter").

## Song-end win/lose comparison

The round outcome is judged by the score array `0x80068798` (word, stride 4 per player), not by the gauge: the gauge drives the dancer level, the score decides the winner.

The evaluation lives in state 0 of the per-player end machine `0x800248c4` (state in `+8`, jump table `0x800104a8`, 101 entries) → `0x80024924`. The comparison at `0x80024984`–`0x80024994`:

```
a1 = 0x80068798 + p*4         ; my score   (sll s1,2 + base)
v1 = (p+1) % 2                ; opponent index (toggle, via /2*2 fold)
a0 = score[p]                 ; lw a0,(a1)
v0 = score[opponent]          ; lw v0,(v1)
slt v0, v0, a0                ; opponent_score < my_score ?
beqz v0 → lose branch 0x80024a18
```

- Win (`my_score > opp_score`, `0x80024998`+): plays the announcer cue `u16 0x80054f90[moveset_index[p]]` (`moveset_index[p]` = the halfword at `0x80068770 + p*4`) on voice slot `0x17` (`0x80035060`, `0x80024998`–`0x800249cc`; the reaction slot is not used); sets struct+6 flag `|= 0x600`; fires effect/sound `0x800267ec`; increments per-player counter struct+8 (`0x800687b0 + p*0x14 + 8`).
- Lose (`my_score < opp_score`, `0x80024a18`): `+8 += 1`, with no win reaction.
- Tie (`0x80024a78`–`0x80024ab8`): state `0x14` for both players, player 0 flagged `0x400`. A tie plays no win pose for either player (the win test is strict).

Higher score wins. No gauge value is read on this path. Each player's evaluation waits until its clip has finished (`clip_advance` `0x800300d0` bit 0, `0x80024944`/`0x80024950`).

Separate from win/lose: state 3 of the end machine (`0x80024ce4`, only for the player flagged `0x400`) does `slt 0xc34f, score` at `0x80024d40`. When its clip ends: if `score > 49999`, level `>= 6` and `PF_AHEAD` (`0x200`), it calls `0x8003ca3c`, the state goes to 10 (the bonus finale) and the gate gets `0x200` (bits `0x101` cleared); otherwise it calls `0x80026868(0x32, 7)` (ambience fade), sets `mode_step = 0` and the state 4. `0x32` is an argument to these two calls, not a reaction id (`.claude/docs/decomp/c_80022958.md` "end_machine").

## Pre-solo / pre-round-end type-8 block

A type-8 move fails when there is not enough room left for the mandatory Freeze: the last move before a switch to solo mode, and the last two moves before round end can never be type 8. This is a runtime failure, not a chart-authoring exclusion, and it is handled inside the same move-result handler `0x80022204`.

The handler tests the move id against the type-8 band and a beats-left counter:

```
0x800223b4  v0 = s3 - 0x1d                ; s3 = move id
0x800223b8  sltiu v0, v0, 7               ; move id in [0x1d..0x23] (29..35) = type-8 column band
            (codes 29..35 are the type-8 anti-diagonal, Scoring.md)
0x800223c4  v0 = [0x80068740]             ; beats left in the current stream code (Timing.md; decremented each beat at 0x80021ac8)
0x800223cc  v0 += 3
0x800223d0  slti v0, v0, 8                ; (room + 3) < 8  ⇔  room < 5
0x800223d4  beqz v0 → 0x80022410          ; room >= 5: move LANDS (jal 0x80026bdc, flag|=1, falls into scoring)
0x800223dc  jal 0x800221c8               ; room  < 5: BLOCK
0x800223e4  ... flags |= 0x900 ; s3 = -1  ; nullify → jump past score/enth store to 0x800225d4
```

The identical guard governs the attack-class branch (`0x800222ac`–`0x800222c4`, same `0x80068740 + 3 < 8` test): attacks are suppressed near the boundary too.

The block penalty is purely a combo/streak reset; there is no gauge deduction. `0x800221c8` is not the enthusiasm-decrease routine (that is the block at `0x80022080`; see "Self-miss penalty"). It only zeroes the per-player struct:

```
0x800221c8(a0 = player):
  struct = 0x800687b0 + a0*0x14
  struct[+4] = 0     ; combo multiplier
  struct[+0] = 0       ; last move played
  struct[+8] = 0     ; last accepted chain code (chain_state)
  struct[+6] |= 2 ; then &= ~0x20   ; set bar-closed bit, clear scored bit
```

Then the blocked move is nullified (`s3 = -1`), so the handler jumps to `0x800225d4`, skipping the score add (`0x80022590`) and the enthusiasm add (`0x800225d0`) entirely. The move yields no score and no enthusiasm change; it just forfeits the combo. The pre-solo final-type block costs 0 enthusiasm: the only effect is a combo/streak reset plus the wasted (unscored) bar.
