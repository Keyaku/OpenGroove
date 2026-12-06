# Move base values and scoring

The move base-value table in the EU executable, how the scoring routine turns a move code into a score and an enthusiasm gain, and the combo multiplier. The table reproduces the published move matrix exactly, including the anomalous `1251`, so the EU release uses the same base values as the Japanese one.

## Table location and record layout

The array is `{s16 enth, s16 score, u32 prompt}` at `0x80056754 + 8*code` (file offset `0x46f54`; the same shape as a dancer's `MoveEntry`; record 0 is a sentinel `{-1, -1, ptr}`). The scoring handler reads `0x8005675c + (code-1)*8` = `0x80056754 + 8*code` (disasm `0x8002255c`-`0x800225cc`). The 35 plain moves are codes 1..35; records 36..179 are twelve 12-record turn blocks, one per move set, reached through the pointer table `0x80056d64[moveset_index]` (14 entries: records `36 + 12k`, k = 0..11; move sets 12 and 13 reuse 5's and 3's blocks). `score_active_turn` takes the entry `(code/10 - 5)*4 + code%10` of the block for the turn codes 50..53, 60..63, 70..73 (`0x80022ac0`–`0x80022b50`, `0x80022b94`+); move code never reads the records 36..179 directly. The layout is proven by the matcher's free-list entry for code `c`, which points at the step record held in `prompt` of record `c` (all 490 free and 168 turn entries, `engine/tests/test_exe_tables.c`).

To reproduce: read 8-byte records from file offset `0x46f54`; `enth` is the s16 at +0, `score` the s16 at +2, `prompt` the u32 at +4.

## The prompt data

The `prompt` pointer is the move's pad prompt, a step record `{u8 n, u8 step[n], 0xff}` consumed by `pad_match_sequence` `0x8002a20c`. The step byte format, the matcher's lists and the engine's reader are in `mechanics/Prompts.md`.

## Normal-mode block (codes 1..35)

The 35 plain moves are stored as the anti-diagonals of the move matrix. Decoded `score` values, grouped by anti-diagonal:

```
100
200  100
300  100  100
400  300  200  100
500  400  300  200  100
1000 900  600  300  200  100
1100 1000 900  700  400  300  200
1251 1100 1100 1000 700  500  300
```

The final group reversed is `300, 500, 700, 1000, 1100, 1100, 1251`, the type-8 column (codes 29..35).

`enth` of codes 1..35: `3,1,1,2,1,1,2,2,2,1,3,2,2,2,1,3,3,3,2,2,1,4,3,3,3,3,2,1,4,4,4,3,3,3,1`.

## Solo-mode block (codes 36..179)

Codes 36..179 are the solo block: exactly 144 = 12 characters x 12 moves (each character = 3 sets x 4 moves). The block ends at code 179; the matcher's free-list pointer table `0x80056cf4[moveset]` follows, which bounds the solo region (`mechanics/Prompts.md`).

All 12 character blocks are byte-identical in the `(enth, score)` columns. The `prompt` pointer also recurs across the blocks: records 0..179 use 100 distinct prompt pointers (codes 1..179: 99), and the solo blocks share them with the normal block and with each other. The prompts are not per-character, since a prompt sequence is shared by every move that asks for it. So solo scores are universal across the cast and the input sequences are shared too. The per-character block layout (identical for all 12) is stored in set order C, B, A (4 moves each):

| Set (branch) | move 1 | move 2 | move 3 | move 4 |
|---|---|---|---|---|
| **C** (hidden)  | score 50, enth 10  | 100, 10  | 2000, 15 | 2500, 15 |
| **B** (lower)   | score 300, enth 9  | 600, 9   | 900, 10  | 1200, 10 |
| **A** (upper)   | score 100, enth 8  | 300, 8   | 500, 9   | 700, 9   |

The `enth` field is the enthusiasm base, the `score` field the score base.

## Formula or hand-made?

The values read back from the EU EXE are hand-made, with arithmetic runs where they were convenient (inferred from the shape of the data). Levels 0..4 of the normal block are close to `100 * (rank from the end + 1)` but level 2 breaks it (`300, 100, 100`, not `300, 200, 100`); levels 5..7 have no common step (`1000 900 600 300 200 100`, `1100 1000 900 700 400 300 200`) and the FREEZE row opens on `1251`, a value no series gives. The enthusiasm bases follow only a loose "the row's first move highest, its last lowest" rule.

In the solo block, sets A (`100 300 500 700`, step 200) and B (`300 600 900 1200`, step 300) are arithmetic, while the hidden set C (`50 100 2000 2500`) is deliberately back-loaded: the worst two-move total (150 against B's 900) and the best four-move one (4650 against B's 3000), the "secret path is best in a 4-bar solo, worst in a 2-bar one" rule as data. A formula reproducing every cell would need per-cell exceptions.

## The scoring formula

Two handlers score moves: the move-result handler `0x80022204` for the free-section codes (1..35, attacks 110.., `0xaa`) and practice, and `score_active_turn` `0x80022958` (called at `0x80020b24` and `0x8002217c` when the turn is `p + 1`) for the active player's turn, from the move set's turn block ("Table location and record layout"); both apply `max(combo, 1)` the same way. The scoring part of `0x80022204` (`0x80022540`+, the same path that holds the enthusiasm-increase store at `0x800225d0`) reads the record by move code `s3` and applies the per-player combo multiplier `s2` (player struct `+0x4`, clamped to at least 1):

```
rec  = 0x80056754 + s3*8
s2   = max(struct[+4], 1)                                  ; 0x80022548 lh; 0x80022550 bgtz, else 1
score[player] += rec.score(+2) * s2                        ; 0x80022578 mult, 0x80022590 add
enth[player]  += (rec.enth(+0) << 8) * (1 + (s2 >> 1))     ; 0x800225b0 mult (8.8 fixed), 0x800225d0 store
```

The table holds pre-multiplier base values; the displayed score is `score x combo`. The solo combo multiplier runs `s2 = 1, 1, 2, 3` across the four moves, which gives the post-combo solo values:

| | move1 (x1) | move2 (x1) | move3 (x2) | move4 (x3) |
|---|---|---|---|---|
| Set A score | 100 | 300 | 500·2 = **1000** | 700·3 = **2100** |
| Set B score | 300 | 600 | 900·2 = **1800** | 1200·3 = **3600** |
| Set C score | 50 | 100 | 2000·2 = **4000** | 2500·3 = **7500** |

Enthusiasm the same way via `(enth<<8)·(1+⌊s2/2⌋)`: moves 1-2 (`s2=1`) give `1+0=1`, so enth x1 (A 8, B 9, C 10); moves 3-4 (`s2=2,3`) give `1+1=2`, so enth x2 (A 18, B 20, C 30). There is no runtime doubling: the table value is the un-multiplied one, and solo carries a fixed `1,1,2,3` combo progression in the four-move sequence.

## Solo callers of the result handler

The handler `0x80022204` has three callers:

- `0x800221a8`: human bar-eval (confirm-gate landing path).
- `0x80020b34`: the CPU update `0x80020890` (`AI.md`).
- `0x800332bc`: practice mode's per-beat handler `0x80032fdc` (mode 22, REST BEATS).

On the practice path the move id is produced by the shared sequence matcher `0x8002a118` (call at `0x80033234`, result `move s1, v0` at `0x80033240`), then handed to the handler as `a1 = s1` at `0x800332bc`. The handler reads the record by that id with no offset of its own. The matcher's lists give codes 1..35, 110 and 170 there, never 36..179. The combo multiplier is the ordinary per-player `struct[+4]`, consumed clamped to `max(combo,1)`; the in-handler increment at `0x80022388`-`0x80022398` is the free-section combo, the battle turn's increment is `0x800229d4` in `0x80022958` ("Combo-multiplier progression").

## Combo-multiplier progression

The combo multiplier `s2` is the per-player halfword at struct `+0x4` (`0x800687b0 + p*0x14 + 4`). It is the same field solo reads.

Advance: routine `0x80022958(a0 = player, a1 = move code)` (`score_active_turn`, `decomp/c_80022958_turn.c`, `.claude/docs/decomp/c_80022958.md`; `struct[+8]` is the last accepted chain code, flag `0x20` is `PF_CHAIN_ACTIVE`; with `a1 == -1` the scoring part is skipped but the dancer-command part still runs):

```
struct = 0x800687b0 + player*0x14
if a1 == -1: return                       ; 0x8002297c
if (struct[+6] & 0x20) == 0: → 0x80022b54 ; no chain active: only a chain start is accepted
if a1 == struct[+8] + 1:                   ; the next code of the chain
    struct[+6] |= 4
    struct[+8]  = a1                        ; remember this code
    struct[+4] += 1                         ; ← COMBO MULTIPLIER ++   (0x800229d4)
    ... combo cues (0x800229e0-0x80022a8c):
        new combo >= 3: reaction u16 0x80054fac[8 - 2*(code/10 - 5)]   ; 0x800261c4
        combo >= 2: fx_start(handle, combo + 5)                         ; 0x80019f20
        combo >= 3: 0x80087666 = p; sound cue 0xf through sfx_play 0x80035204 (not the reaction slot)
else: a1 = -1                               ; 0x80022ca0 — no increment
```

In a turn the multiplier is +1 for every accepted chain step: a chain starts at a code with `code % 10 == 0` and continues only with `code == chain_state + 1`. In free sections (`0x80022358`-`0x800223a0`) the combo grows when the code is `r` or `r + 1`, `r = move_row_index(last_move)` (`r` only for the specials 29..35), and otherwise resets to 0 (a special is then rejected).

Reset to 0, at three sites, each clearing `struct[+4]=0`, `struct[+8]=0` and the flag bits together:

- penalty handler `0x800221c8` (`0x800221e4`), on a scoring miss/penalty.
- CPU-update check `0x800208c8` and human-update check `0x80021d80`: on every stream-code edge (gate bit `0x20` of `0x8006875c`, scored or not) the combo, the chain code and `PF_CHAIN_ACTIVE` are cleared (`0x800208dc`-`0x800208e8`); flags `0x106` are cleared every frame (`andi 0xfef9`, `0x800208cc` / `0x80021d80`).

Consumption: the scoring routine (`0x80022548`) reads `s2 = struct[+4]` and clamps `bgtz -> else s2 = 1` (effective `max(combo,1)`).

This reproduces solo `1,1,2,3` mechanically: the first move starts with combo `0`, clamped to `1`; each consecutive accepted step adds 1, so the raw values `0,1,2,3` are used as `1,1,2,3`. Solo is not a special table; it is this rule with an unbroken 4-move streak.

Struct `+0x8` is the last accepted chain code here, and also the dancer state machine's state (the `chain_state` union; the continue countdown steps it and the song-end comparison increments it, `Enthusiasm.md`): one physical halfword used by different phases. Not known: whether those uses are always disjoint.
