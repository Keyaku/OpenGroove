# Enemy AI: move and attack decision

How the CPU opponent decides what to play, from the EU executable (`SCES_013.13`). Addresses are virtual (file offset = `vaddr - 0x80010000 + 0x800`).

## Entry and dispatch

The per-player AI think routine is `0x80020b50` (`a0` = player index `p`). Its single caller is `0x800209f8`, inside the per-player update at `0x80020890` (`.claude/docs/decomp/b_8001be08.md`). `0x80020b50` runs only in a free section (turn level 0); on the CPU's own turn `0x80020ee4` runs, on the other player's turn neither. The caller runs at the confirm pulse only (`andi 2`, `0x80020940`); on each pulse it checks `PF_SPECIAL_DONE` (`0x1`: clear `0x10`, done), then `0x80`, then the turn `(gate >> 2) & 3`, with `flags = lhu(struct+6)`, `struct = 0x800687b0 + p*0x14`:

- Steal stun (`flags & 0x80`, checked at `0x800209a0`): decrement the countdown `struct+0xa`; while `> 0` bail (`0x80020b08`), on reaching 0 clear the `0x80` bit. The CPU, hit by a steal, makes no move until the countdown runs out.
- Otherwise branch on the turn `(gate >> 2) & 3` (the turn bits of `0x8006875c`; `srl` at `0x800209a8`, `andi 3` at `0x800209dc`):
  - `0`: `jal 0x80020b50` (the decision routine below); the result move id goes to `s1`.
  - `p + 1`: `jal 0x80020ee4` (the CPU's turn move; reads the global counter `0x80068751` and the score `0x80068798 + p*4`). It returns a turn code (`0x80020ee4`–`0x80021028`): 70 if `score*4096 / ((cnt+1)*1000) >= 0x800` else 60; 50 one time in 20; `chain_state + 1` while `PF_CHAIN_ACTIVE`; -1 one time in 20 while `cnt < 0x33`. That is a chain start 50/60/70 by score against the counter, then the chain's next code.
  - the other player's turn: neither.
- After the call, only with a steal pending (`flags & 0x10`, `0x80020a38`): if the chosen id is `0xaa`, clear `0x10` and reset the countdown (`0x80020a48`); otherwise code -1, `flags |= 0x80`, take one off the countdown and queue reaction `0x21` (`0x80020a60`–`0x80020a6c`). Then any -1 code: `player_reset`, -20% if `0x800` else `-0x300` (`0x80020a80`–`0x80020b00`).

So the CPU makes one decision per confirm pulse: `0x80020b50` in a free section, `0x80020ee4` on its own turn; the countdown is the stun after an undodged steal.

## Decision routine `0x80020b50`

The structure and the semantics of the move generators are read from the disassembly.

### Progress segmentation (aggression ramp)

The routine reads the run's difficulty byte `cnt = lbu(0x80068751)` (one byte below stage id `0x80068752`): seeded by the difficulty at the run's start, stepped and clamped between rounds, carried across the run (`Runs.md` "The difficulty is one byte"); within a round `0x80020ca0` adds 1 each time the CPU declines a pending steal. `cnt` segments the run into four aggression tiers, producing `seg` (move-generator selector) and `thr` (special-move probability in %):

| `cnt` range | `seg` | `thr` (% chance of special) |
|---|---|---|
| `< 30` (`0x1e`) | 0 | 10 |
| `30 ... 49` (`0x32`) | 1 | 25 |
| `50 ... 79` (`0x50`) | 2 | 35 |
| `>= 80` | 3 | 0 |

Aggression rises as the run progresses (the counter is the difficulty curve, `Runs.md`), then specials are disabled in the final tier (`thr = 0`).

### Special / attack roll

At `0x80020c28`, gated on the per-player struct: only if the steal-pending bit `flags & 0x10` is set and the combo multiplier `lh(struct+4) < 5`:

```
r = rng() % 100              ; rng = 0x80050250, /100 via magic 0x51eb851f
if r < thr:  return 0xaa     ; id 170 = the steal-cancelling code -> 0x80020ec0 (epilogue)
else:        cnt += 1        ; fall through to normal pick
```

The CPU plays the steal-cancelling code `0xaa` (id 170, the square-button entry of every free list, slot 8) with probability `thr`% per decision while a steal is pending on it and its combo is below 5. `cpu_player_update` clears `0x10` and the countdown (`0x80020a48`) and the move-result handler `0x80022204` sets flag `0x4` (`0x80022318`). Reaction `0x16` is the human's undodged-steal cue; the CPU's is `0x21`. The `cnt += 1` also runs when `combo >= 5` (`0x80020c40` -> `0x80020c94`): with a steal pending the counter rises on every decision that does not return `0xaa`.

`0xaa` / 170 is defensive and resolved in the update itself, distinct from the landed-attack code `0x6e` / 110 (windup +3, flag `0x8` queue) decoded in `Enthusiasm.md`. The CPU's attack is code `0x6e` from the two generators below.

### Normal move pick

When no special is rolled, `seg` selects the move generator (`0x80020ca8` cascade):

- `seg 0` or `1`: `0x800210d4`, the easy attack decision (`0x800210d4`–`0x800211c8`): reads the per-player word `0x80068748 + p*4` and the `active_player` byte `0x80068782`; returns attack code `0x6e` (and sets bit 0 of `0x80068748 + p*4`) when that bit is clear, `rand()` is even, the active player's combo is `>= 4` and its last move's level is `>= 2`; else -1.
- `seg 2` or `3`: `0x800211cc`, the hard attack decision (`0x800211cc`–`0x80021290`): with attack stock `+0xe > 0`, an even `rand()`, the active player's last move level `>= 3` and the CPU's own score below the active player's, returns `0x6e`; else -1.

The generator returns the chosen move id into `s0`. The tail (`0x80020d10` on) compares the combo `lh(struct+4)` against `s5` (= `cnt/10 + 1`, computed at the routine head). Below the cap (`combo < cnt/10 + 1`) the CPU picks the chain's next move through `0x8002102c` (`0x80020db0`–`0x80020ebc`). At the cap it plays `rand()%3 + 1` one time in three; otherwise it sets `flags |= 0x800` (`0x80020da4` / `0x80020dac`, `sh v1,6(s0)`) and returns -1: an armed miss. This is the `0x800` setter cross-referenced in `Enthusiasm.md`: `0x800` is raised here and by the human input path at `0x80021fa8`.

A concrete move id is chosen by `0x8002102c` (`ai_pick_chain_move`): 1 with no previous move, else `move_row_index(last)` or one more, the first only when `hard` and the level allows. On the CPU's own turn the code comes from `0x80020ee4` ("Entry and dispatch").

## The CPU's attacks on the real game

Measured with pcsx-redux and `tools/trace/battle_dump.lua`.

- With player 1 idle the CPU never played the attack clip (63) in about 8000 battle frames on each of HEAT's, FRIE's, HAM's, KERY's and PINK's stages; holding player 2's steal-pending flag (`0x800687ca |= 0x10`) and the counter at 50 (`BD_POKE`) for 5300 frames on FRIE's stage did not produce one either. So the `0xaa` code alone does not make an attack; what lands one (the `0x6e` bucket's energy test in `0x80022204`) needs a player that actually plays (inferred).
- With a scripted player 1 (`BD_PLAY=1`, FRIE's stage, the first ladder battle): when player 1 spends its two attacks, enters its turn chains (codes 50 -> 53) and climbs the free list's rows in the free sections (combo up to 6, leading 53100 to 24000 at the end), the CPU queues an attack (player 2 flags `0x0c`, clip 63 for 99 frames at battle frame 3710) and player 1 takes the hit (flags `0x892`, clip 75). This matches the easy branch of the decision: once a round, on an even rand, while the active player's last move is level 2 or more and its combo 4 or more.
- Player 1's own attack is a triangle confirmed in a free section (every move set's free list, slot 7, code 110) while its stock (PlayerState `+0xe`, 2 at the start) lasts; the moves stand in rows by level (codes 1 | 2 3 | 4 5 6 | 7 .. 10 | ...) and the combo grows while each move is one of the two below the last one in the next row.
- `engine/tests/test_attack_replay.c` replays FRIE's orb from a recorded attack capture: 38 of 38 changed frames with both events.

## Key addresses

- Per-update `0x80020890`; decision routine `0x80020b50`; continuation `0x80020ee4`.
- Attack decisions: easy `0x800210d4`, hard `0x800211cc`; chain pick `0x8002102c`.
- Run difficulty byte `0x80068751` (`Runs.md`); `0x80068782` is `active_player` (the human's port; the generators read it to pick the side, see `FrontEnd.md`); the difficulty setting is `0x80068762`; stage id `0x80068752`.
- RNG `0x80050250`. Per-player struct `0x800687b0`, stride `0x14` (flags `+6`: `0x1` special done, `0x2` reset, `0x10` steal pending, `0x80` steal stun, `0x800` move armed; combo `+4`; countdown `+0xa`; attack stock `+0xe`). CPU word `0x80068748 + p*4` (bit 0 = easy attack used); score `0x80068798 + p*4`.
