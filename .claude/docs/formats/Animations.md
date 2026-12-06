# Dancer animation: clip set, codec, names and the alternate chains

The per-character animation set of the original game: the Dance View taxonomy and the clip budget, the delta-coded clip stream in entry 1 of a character's `P_<CODE>A2.DFS`, how move ids map to clips, playback speed, and the second root of a dancer's rig (the alternate hands and bodies). The decoder is `tools/mesh/extract_char_anim.py`; `tools/formats/decode_cels.py` is a first-pass reader whose plain-s8 delta read mis-decodes the escape codes. The mesh in entry 0 is in `formats/Meshes.md`. Character codes are the file codes (`FRIE`, ...; `.claude/docs/mechanics/Runs.md` "The dancer id").

## Dance View clip set

The original has a Dance View option: pick a character and play back a chosen animation for display only (no scoring). Its menu enumerates the character's named animations, which gives the taxonomy of the move set. The list below is for `FRIE`.

| Group | Labels | Count |
|---|---|---|
| Neutral / idle | `NEUTRAL` | 1 |
| Alphabet move slots | `A` … `Z` | 26 |
| Extended alphabet | `ZZ`, `ZZZ` | 2 |
| Finishers | `FINISH1` … `FINISH7` | 7 |
| Solo sections | `SOLO_{4,8,16}_{A,B,C}` (length × variant) | 9 |
| State / locomotion | `WAIT`, `WALK`, `INDIVIDUAL` | 3 |
| Attacks | `ATTACK1`, `ATTACK2` | 2 |
| Dodge | `DODGE` | 1 |
| Hit reactions | `HIT1` … `HIT3` | 3 |
| Status | `TIRED`, `CAUGHT` | 2 |
| Knockdown / win | `DOWN1` … `DOWN3`, `WIN1` … `WIN3` | 6 |
| Defeat / fever | `LOSE1`, `LOSE2`, `FEVER1`, `FEVER2` | 4 |
| Total | | 66 |

The `SOLO` length numbers (4 / 8 / 16) are solo-section bar lengths; the `A`/`B`/`C` suffix is the per-length variant.

The stored clip count is 84 per character (85 for ROBO, whose extra clip follows `FEVER2`), not 66. The character animation lives in DFS entry 1 (`P_<CODE>A2` e1), a delta-coded keyframe stream of 84 clips (85 for ROBO) × 60 channels × about 28 keyframes. Both `FRIE` and `KERY` have 84, a fixed engine format with a shared move and channel budget. The 18 clips beyond the 66 named moves are the 15 `_alt` transition variants and the DOWN pair halves (layout under "Clip names").

## The e1 clip stream

Entry 1 holds 84 clip blocks (85 for ROBO). It was decoded from the EXE's animation engine (`fcn.80015aa8` bind, `fcn.80015c64` seek, `fcn.80015d2c` delta walk, `fcn.80015f4c` RotMatrix apply) and matches the engine's live channel state bit-exactly in the frozen battle RAM (60 of 60 channels, both players, clip 60 at keyframe 13).

```
clip header (file offsets):
  +0x00 u32 blockSize          next clip = +4+blockSize; a u32 0 ends the list
  +0x04 u32 hdrlen             (0x1c → records start at +4+hdrlen+4 = +0x24)
  +0x08 u16 keyframes          raw frame count of the clip
  +0x0a u8  rate               frames per stored keyframe (seek divides by it): the seek's key is
                               f / rate, except the last frame (keyframes − 1), which takes key
                               (keyframes − 2) / rate + 1; played frames blend two keys (see "Playback speed")
  +0x0b u8  ngroups            = 19 for all 14 dancers (fixed engine rig)
  +0x0c u8  node_ids[ngroups]  the on-disc channel→node-group map
  +0x20 u32 record region length (0x77c for FRIE: 60 records fill it, last ends +0x79a + 2 pad)
records @ +0x24: {u16 len}{s16 seed}{escape-coded deltas}, next = rec+len:
  first 3   = ROOT TRANSLATION channels (x,y,z) → track-0 matrix T (node 0's translation = value x 16 in model units, see "Root translation")
              (in the world: A_POS = A_XFORM_T + value x scale / 256)
  then 19×3 = EULER channels (x,y,z per group, node_ids order) → RotMatrix
```

Delta escapes (one delta per stored keyframe; `value[k] = value[k-1] + d`):

- euler channel: byte `0xF0..0xFF` → two-byte delta `signext12(((b<<8)|next) & 0xfff)`; else `d = b − 0x78` (range −120..+119)
- root channel: byte `0x80` → two-byte delta `(hi<<8)|lo`; else `d = s8(b)`

Apply: an euler triple (4096 = 360°) goes through libgte `RotMatrix` (`M = Rz·Ry·Rx`) and replaces the node's rest rotation; translations stay the disc TRS packing. Clip group ids land on WorkCel nodes through a per-character 30-byte map (`CharStruct + 0x36b4` = WorkCel + 0x36a0 at runtime), written by the character's overlay init function. The overlay is the `DBI_` entry of `P_<code>A1.DFS`, loaded at `0x801da7e4`, with the function table at `0x80057f1c` in the EXE (row 0 = P1 slot, row 1 = P2 slot). All 14 maps are frozen in `extract_char_anim.NODE_GROUP_MAPS`: identity 0..18 for most dancers; FRIE and SYOW skip nodes 13–14 (head children), HEAT skips 13, STRI skips 13 and 17, GAS skips 12, KERY skips 4 and 14–17, KITY skips 4–10, PET and SHOP are sparse.

### Runtime layout: the per-player anim struct

Per player in the battle RAM, the anim struct `s3` = WorkCel base − 0x14 (P1 `0x80134b54`, P2 `0x801aec84`; globals `0x800693e8` / `0x800693f0`). The clip table (pointers to clip+4) is at `s3+0x4750` = `WorkCel+0x473c`, pointed to by `s3+0x3708`; its count is at `s3+0x3704`. The play context is at `WorkCel+0x3700`: `{clip_ptr, u16 clip_id, u16 kf_count, u32 cur_kf}`, then the original and live per-channel cursors at ctx+0xc / +0x180, the seeds at ctx+0x2f4, and the live values at ctx+0x3ec (root) and ctx+0x3f4+id·8 (euler triples).

### Root translation

The three root channels are absolute positions. They land, with R = RotMatrix of the group-0 euler triple, in slot 0 of the pose: the 30-MATRIX array at `WorkCel+0x2f00` (index = map slot; slot 0 is the root, T = the root channels / 2). `0x80015f4c` writes the array directly when the sub-frame is 0 (`0x80030d60`); otherwise it decodes both keys into two cached banks at `WorkCel+0x3be4 + k·0x3c0` (`0x80016b30`) and blends them into `WorkCel+0x2f00` (`0x80015738`, translation `0x8004a920`), then crossfades with `+0x32d4` (`0x80031014`). `WorkCel+0x3fa4` is bank 1's slot 0 (T = the live root / 2) and `+0x3fc4` / `+0x3fe4` / `+0x4004` are its slots 1..3 (nodes 1..3's rotations; T.x zeroed by `0x80016008`, T.y and T.z not written). The slot-0 matrix (Track0) replaces node 0's rest local entirely (the disc s5 seed translation is only the loader's static placement and does not participate during play): `W_node0 = P_player · Track0`, where P = VIEW · placement, with T = stage position and R = yaw · diag(6150/4096 · s, −s, −s), s ≈ 131/4096 (with W = `node+0x6c`, P = diag(197.1, −131.3, −131.3)/4096 on both players; the Y-up to Y-down flip and the x stretch come from VIEW, `formats/Meshes.md` "Pose pass: the per-node world matrix", so the factor is 6150/4096 = 1.5015, not exactly 1.5; against `node+0x2c`, P = diag(131.5, 131.3, 131.3)/4096, scale `cs+0x43a8` = 132). On both players of the battle RAM (clip 60 kf 13) the track R matches the ported RotMatrix to ±1 lsb and `P = W_node0 · Track0⁻¹` is the same clean placement for P1 and P2.

In the body's model units (the frame of the nodes' TRS translations and the vertices) node 0's translation is the channel value × 16: the engine poses node 0 at T = channels × 16 (`engine/src/app/scene.c` `BUST_ROOT_TO_MODEL`), which puts every body node of the battle RAM within 2 px of the real matrices (`tests/test_pose.c`, node 0 and nodes 1..20). FRIE's rest root (the trans field, before the 0.375 placement) is 24285 and its idle's first key × 16 is 24000. The track matrix's own T in the battle RAM reads as the decoded value / 2; that figure was not re-read against the × 16 frame. `tools/mesh/extract_char_anim.py --root-motion` writes × 16 absolute positions.

## Clip names

### The labels: `BIN1/VIEW.DBI`

The labels are stored on disc as ASCII in the `VIEW.DBI` container (the Dance View overlay; `formats/Containers.md`): a `DBI_` name-index container of 182 records in 5 language sections (English, French, German, Italian, Spanish), a shared single-letter glyph block, and trailing `printf` formats (`%2d`, `%s`, `---`). Parse it with `tools/formats/dbi_unpack.py`.

The English section is the canonical VIEW index order: indices 0–36 are the reaction and state clips, 37–64 the glyph block (`ZZZ`, `ZZ`, `Z` … `A`), 65 `NEUTRAL`. The French, German, Italian and Spanish sections (28 records each, indices 66–177) localise the state labels (`GAGNANT*` / `GEWONNEN*` / `VINCI*` / `GANAR*` = win, etc.) and exist for the on-screen labels, not as extra animation states; the `SOLO`, `FINISH` and letter labels are English only.

| idx | name | semantic state |
|----:|------|----------------|
| 0,1 | `FEVER2`, `FEVER1` | fever / groove ramp |
| 2,3 | `LOSE2`, `LOSE1` | song-end loss pose |
| 4,5,6 | `WIN3`, `WIN2`, `WIN1` | song-end win pose (variant by level) |
| 7,8,9 | `DOWN3`, `DOWN2`, `DOWN1` | knocked down (hit by attack) |
| 10 | `CAUGHT` | move stolen / caught |
| 11 | `TIRED` | low-enthusiasm idle |
| 12,13,14 | `HIT3`, `HIT2`, `HIT1` | combo-hit reaction |
| 15 | `DODGE` | attack dodged |
| 16,17 | `ATTACK2`, `ATTACK1` | attack pose |
| 18 | `INDIVIDUAL` | solo spotlight |
| 19,20 | `WALK`, `WAIT` | idle locomotion |
| 21–29 | `SOLO_16_C/B/A`, `SOLO_8_C/B/A`, `SOLO_4_C/B/A` | solo-mode dance clips (per 16/8/4-step moveset × C/B/A class) |
| 30–36 | `FINISH7` … `FINISH1` | finish pose per dancer level (7→1) |
| 65 | `NEUTRAL` | neutral idle (closes the English section, after the glyph block) |

EXE tables carry VIEW indices (for example the win-pose table `0x80054f90`, `mechanics/Enthusiasm.md`). The VIEW index is not the e1 clip index.

### Move ids and the e1 clip layout

The engine selects clips through a move-id space translated by EXE byte tables (`fcn.80030160`; `dancer_cmd` `0x800301fc`–`0x800302d0`). The tables are global: `dancer_cmd` indexes them with the move id alone (no dancer id, no side), so all 14 dancers' e1 archives share one clip numbering.

- `0x80055884`: the command moves, move ids 0..35 → clips `0 1 2 3 4 5 7 8 9 11 13 14 15 17 19 21 22 23 25 27 29 31 32 33 35 37 39 41 43 44 45 46 47 48 49 50`.
- `0x800558a8`: 15 transition-variant rows, stride 4, `{base, alt, from0, from1}`: the move's clip `base` is replaced by `alt` when the dancer's current clip is `from0` or `from1`. The rows: `5 6 3 3`, `9 10 5 6`, `11 12 7 7`, `15 16 9 10`, `17 18 11 12`, `19 20 13 13`, `23 24 15 16`, `25 26 17 18`, `27 28 19 20`, `29 30 21 21`, `33 34 23 24`, `35 36 25 26`, `37 38 27 28`, `39 40 29 30`, `41 42 31 31`. A letter move has its `_alt` start when it directly follows the one earlier move named by the row (or that move's own `_alt`): the alternate is a transition from a given preceding move, not a parity pick.
- `0x800558e4`: the solos, a dense 9-byte table indexed `3·(decade−5)+units` → `51 54 57 52 55 58 53 56 59`.
- `0x800558f0`: the states 100+; `0xff` is unmapped, which `dancer_cmd` passes on as clip `0xff`.
- `0x80055940` / `0x80055948`: the two-part DOWN moves (ids 200–202) play the pairs `71 73 75` / `72 74 76` (`decomp/e_8002f628.md`).

The Dance View overlay's 66-entry menu → move-id table at `0x8009fe00` pairs 1:1 with the VIEW.DBI English names (menu order is the reversed VIEW.DBI English index order; a second per-entry byte table follows at +0x44). With it, the e1 clip layout is:

| Clip | Name | Move id |
|---|---|---|
| 0 | `NEUTRAL` (the Dance View neutral pose) | 0 |
| 1–43 | letters `A`..`Z`, `ZZ`, `ZZZ` (alphabetical in move-id order) plus the 15 `_alt` transition variants | 1..28 |
| 44–50 | `FINISH1`..`FINISH7` (ascending) | 29..35 |
| 51–53 | `SOLO_4_{A,B,C}` | decade = class (5x = A, 6x = B, 7x = C), units = bar length (0/1/2 = 4/8/16) |
| 54–56 | `SOLO_8_{A,B,C}` | |
| 57–59 | `SOLO_16_{A,B,C}` | |
| 60 | `WAIT` (the battle idle's label) | 106 |
| 61 | `WALK` | 100 |
| 62 | `INDIVIDUAL` | 105 |
| 63, 64 | `ATTACK1`, `ATTACK2` | 110, 111 |
| 65 | `DODGE` | 170 |
| 66–68 | `HIT1`..`HIT3` | 120–122 |
| 69 | `CAUGHT` | 124 |
| 70 | `TIRED` | 123 |
| 71–76 | `DOWN1`..`DOWN3` pairs (fall / floor halves) | 130–135 |
| 77–79 | `WIN1`..`WIN3` | 140–142 |
| 80, 81 | `LOSE1`, `LOSE2` | 150, 151 |
| 82, 83 | `FEVER1`, `FEVER2` | 160, 161 |

Inferred: clip 69 is `TIRED` and clip 70 `CAUGHT` by the Dance View menu's pairing (moves 124 / 123); the overlay's label lookup is not traced.

The solo groups are settled by clip length: the three groups get longer in order (FRIE: about 80, 140 and 260 frames). The full table is `extract_char_anim.CLIP_NAMES`; the engine reads the tables through `game/animmap.c` (via `script/content.c`). The ponytail and prop roots are not clip-driven (procedural idle oscillators).

## Playback speed

A clip is `keyframes` frames long (header `+0x08`) and stores one key per `rate` frames (`+0x0a`, the key stride: 2 or 3 for the battle clips; FRIE has 36 clips at 2 and 48 at 3, its battle idle (clip 60) at 3; KAPO has 65 at 3; the other twelve dancers use 2, except clip 70 at 1); frame f shows a blend of keys ⌊f / rate⌋ and ⌊f / rate⌋ + 1 by the remainder. The battle advances the frame by DancerCtrl's 4.28 rate every 50 Hz tick:

| command | rate | clip speed |
|---|---|---|
| tick offset `0xf8000000` (intro idle 0x6a, ready clip 0x69, reactions) | `0x9999999` = 0.6 frames per tick | 30 frames/s = 15 keys/s at rate 2 (10 keys/s at rate 3, FRIE's idle) |
| a move aimed at a beat (`ticks_to_beat(k)` = `beat_times[counter + k] - clock + 5`) | fitted to the sync points over the tick span | e.g. clip 0 (53 frames) over 104 ticks (4 beats at 26) = 25.5 frames/s |

Basis: the battle RAM's DancerCtrl rates (0.6 on the ready clip; 0.5 and 0.644 on 104-tick moves) and the poses fitting key = frame / 2 (`Rendering.md` "The dancers' placement and movement"). `tools/mesh/extract_char_anim.py --fps` defaults to 30.

## The second root in a battle

A dancer's e0 has three roots chained by `node + 0xec`: the body (node 0), a second root of 4..7 type-1 nodes (HEAT 20..23, STRI 22..28, FRIE 21..25, HAM 19..22, KERY 24..27, HIRO 19..24, GAS 20..26, KAPO / PINK / ROBO 19..22, KITY 26..29, SYOW 21..26; PET and SHOP have a single type-0 node, 15 and 11) and the type-4 prop rig (`formats/Meshes.md`). WorkCel node links: `+0xe0` parent, `+0xe4` next sibling, `+0xe8` first child, `+0xec` next root. The dancer build (EXE `0x80039524`) walks every root with the walker, builds the prim pools for the first two (`FUN_80029d4c` while the root count < 2), runs the dancer overlay's init (`0x80057f1c`), then starting at node 0's `+0xec` (`CharStruct + 0x100`) follows the chain through `+0xe8` and clears each child link (`sw zero, 0xe8` at `0x80039884` for the companion's chain, the dancer-10 path through the struct at `*(out + 4)`, and at `0x800398cc` for the dancer's own); the post-build hook (`0x80057f8c`) runs last, at `0x80039ae0`. In a battle none of the chain is transformed by the clip path. Read from the HEAT-vs-HIRO dumps at vsync 700 / 1000 / 1300 and the frozen FRIE battle RAM:

| Dancer | Chain | Drawn in the real battle |
|---|---|---|
| HEAT (P1) | 20..23 | none: pools all zero in every dump |
| FRIE (P1 and P2) | 21..25 | none: zero matrices, pools zero or stale |
| HIRO (P2) | 19..24 | node 24 at vsync 700, swapped in under node 17 by a clip event (below); none at 1000 and 1300 |

The engine hides the chain (`bust_char_hidden_nodes`, `engine/src/model/model.c`): drawn at its rest placement it makes stretched "stray vertex" faces (30..145x their rest size, `engine/tests/test_stretch.c`). The name "ponytail" for FRIE's nodes 21..25 (`decomp/Functions.md`, `pose_from_ram.PONYTAIL`, which re-poses them from the disc rest for its exports) is not supported by the battle captures: the battle never draws them.

### The chain is the alternate hands

A clip's action events (clip header `{type 1, frame, arg}`, `decomp/e_8002f628_dancer_anim.c`; the engine parses them into `bust_clip.events`, equal to the RAM's header table for all 84 FRIE clips, `tests/test_pose.c`) call `char_event_a` (`0x800391dc`, table `0x8005940c + 4 * dancer + 0x38 * side`) and so the dancer overlay's hook. The hook rewrites a body node's first-child link (`node + 0xe8`) to one of the chain's nodes and moves the hand's shadow piece onto the node it swaps in. The shadow list is at `CharStruct + 0x36d2` (`Rendering.md` "shadow_draw"); `+ 0x36dd` / `+ 0x36df` are its entries 11 and 13 and not hand slots; FRIE writes entries 13 and 15, `+ 0x36df` / `+ 0x36e1`. Commands 1 and 4 are the slots' defaults and are issued at every clip start.

- HIRO: node 14's child is 15 / 19 / 21 / 23 for commands 1 / 2 / 3 / 0x708; node 17's is 18 / 20 / 22 / 24 for 4 / 5 / 6 / 0x709.
- HEAT: node 15's child is 16 / 20 / 21 (commands 1..3); node 18's is 19 / 22 / 23 (4..6).
- In the HEAT-vs-HIRO dumps HIRO's node 17 has child 24 at vsync 700 (shadow entry 13 = 24) and 18 at 1000 and 1300.
- A swapped-in node takes the default child's local transform (translation and clip rotation): HIRO's node 24 sits under node 17 at (-100, -6725, 48) against node 18's rest (-88, -6775, 0), within the RAM matrices' precision. The chain's own rest translations are a display row (x steps of -9790), not wrist offsets.

The hooks were read in r2 from the dumps (HIRO P2 hook `0x801dec78`, HEAT P1 hook `0x801dc314`) and the hooks of all eleven dancers run in the emulator. The whole table is the content scripts' `hand_swaps` section (eleven dancers; SYOW, PET and SHOP have no hand commands), computed by `engine/src/extract/extract_dancer.c` (the port of `tools/mesh/gen_hand_swaps.py`) and applied with the dancer scripts' `shadow_writes`; `engine/tests/test_stretch.c` measures the swapped poses and finds no stretched face.

### SYOW's alternate body chain

SYOW's post-build hook (`0x80057f8c[5]` = `0x801dd338`, run after the init) fills the second root's nodes 21..26 from body nodes 1, 8, 9, ...: node 21 takes node 1's first `0x28` bytes and next sibling (node 2), node 22 node 8's, and so on, linking them to each other. It then calls its `char_event_a` hook (`0x801dab14`) with `0x10000`, whose branch (`0x801dae38`) makes node 0's first child node 21 and sets shadow pieces 1 and 6 to nodes 21 and 22. Command `0x10001` (`0x801dae50`, reached from command `0x5dc` through `0x801daf48` when a counter is at least 7) puts node 1 back, and pieces 1 and 6 back to 1 and 8. The live game's shadow list (pieces 21 and 22) shows a battle in the `0x10000` state, so the game draws SYOW with the chain 21.. in place of 1, 8, ....

The chain is SYOW carrying her pet: the post-build makes 21 / 22 / 25 / 26 take the matrices and rest values of 1 / 8 / 9 / 10 with relinked children (`decomp/overlay_dancers.md` "The rig"). `0x10001` fires once, from hand command `0x5dc` (`0x801daf48`) when not in play mode 4 and SYOW's combo (`PlayerState + 4`) is above 6: the pet is released (drawn, slides down and aside) and the body chain goes back to node 1 (`overlay_dancers.md` "The companions"). The engine draws the carry chain from the rig (`rig_pose`) and runs the release (`syow.bdat` `[companion]` `release`): the rig's writes and the shadow list's (`0x801dae50`: `sb 1, 0x36d3(s1)`, `sb 8, 0x36d8(s1)`, and the second head node `+0x36f3` = 8), both extracted under the command `0x10001` (`[rig_writes]`, `[shadow_writes]`; `battle_setup.c` `companion_release`, `tests/test_shadow_nodes.c`). Without the shadow writes pieces 1 and 6 stay on the unlinked carry nodes, whose matrices stop there: a shadow left where she let the pet go. A clip's start rewrites only what its commands 1 and 4 write (the two hand pieces, back on the default hands: `model/shadow_nodes.c` `bust_shadow_clip_start`), so the release's two pieces stay on her body for the rest of the round (`tests/test_shadow_nodes.c`; in a 1280-wide autoplayed round her torso's shadow stays within 11 pixels of her pelvis's from the release to the end).
