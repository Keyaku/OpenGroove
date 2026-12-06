# The dancers' spark-burst effects

The effects a dancer plays on combos, attacks and hits: the kinds `fx_start` selects, their sprites, palettes, motion and sounds, and how they were checked against the real game. Source: `decomp/a_800156c4_fx.c` (`fx_start` `0x80019f20`, `fx_burst_init` `0x8001b390`, `fx_spark_angles` `0x8001b57c`, `fx_burst4_update` `0x8001ba88`), `decomp/b_8001be08_fx.c` (`fx_burst5_update` `0x8001be08`, `fx_burst8_update` `0x8001c19c`, `fx_spark_init` `0x8001c6e8`, `fx_spark_fade` `0x8001ca64`, `fx_ring_draw` `0x8001cd48`), `.claude/docs/decomp/a_800156c4.md` "Effects". Engine: `game/fx.[ch]`, `engine/tests/test_fx.c`.

## Kinds

`BUST_EV_COMBO_EXPR` is `fx_start(dancer, kind)` (the rules emit `combo + 5` on a chain step and `combo + 1` / the attack animation on a special):

| kind | effect |
|---|---|
| 2 / 0x66 | rising sparkles |
| 3 | flash |
| 1 | orbit |
| 4 / 5 | ring pulses |
| 6 | four sparks |
| 7 | five sparks |
| 8 | eight sparks and a glow |

Kinds above 8 do nothing.

Every effect sprite uses `kyotu00`'s page (`tab + 0x16`, the page word of entry 0 of the table `tab = 0x8005904c`, stride `0x30`) with a palette of the same table plus the row `clut_off / 0x40`, by the function:

| Functions | Palette | Code |
|---|---|---|
| the rising puffs (`fx_rise_particle`), the orbit (`fx_orbit_update`), the flash (`fx_flash_update`) | `kyotu10`, entry 1 (`tab + 0x44` = `0x80059090`), VRAM (976, 64), 16 rows | `lhu 0x44` at `0x8001a67c`, `0x8001a6fc`, `0x8001a7c8`, `0x8001a874`, `0x8001ae0c`, `0x8001aeb8`, `0x8001af80`, `0x8001b024`, `0x8001b128`, `0x8001b198`, `0x8001b318` |
| the bursts' sparks (kinds 5 to 8) | `kyotu12`, entry 3 (`tab + 0xa4` = `0x800590f0`), VRAM (992, 64) | `lhu 0xa4` at `0x8001bcf8`, `0x8001c048`, `0x8001c42c`, `0x8001c608`, `0x8001cc98` |

The frozen battle RAM holds the two CLUT words `0x103d` and `0x103e` there. `kyotu10` (sub-entry 2 of `DFS1/G_COMM_<lang>.DFS`, a palette-only TIM) is the same 16 rows in VRAM on every stage (captures on HAM's, KERY's and KAPO's stages and in the winner's sequence).

## Checked against the real game

`engine/tests/test_fx_replay.c` replays per-frame captures of both dancers' effect blocks (`tools/trace/battle_dump.lua`: `CharStruct + 0x4444..0x474f`, the root, the scale words):

- FRIE's stage, battle frames 300..6000 (kinds 4, 7, 8: all 528 changed frames).
- HEAT as the scripted player 1 (`BD_PLAY=1`) against the CPU on each of the other stages (cut to the fx layout by `tools/trace/dump_split.py`; kinds 2, 4, 5, 6, 7, 8 and 0x66, about 17 000 frames).
- Kind 1, 447 frames, with three captures that add the head nodes, `+0x36f0..f3` and nodes 0..31's `+0x40..+0x5f` per dancer.

Loading a frame's block into `game/fx` and running one frame (or starting the effect when its kind changed) reproduces the next frame's block in every changed frame. Kind 3 did not occur (it is unreachable, below). A few frames make up to about 100 `rand()` draws before the effect's (the rules' and the other dancer's); the replay searches 128. From the replays:

- The start comes before the frame's update. `battle_dump.lua` writes a block at every vsync and a game frame is 2 ticks long, so a dump can fall inside a game frame: between the start and the update, or inside `fx_dispatch` between two records (61 frames in these captures: the update is split over two dumps). When both players start an effect in one frame, player 1's is often dumped before the vsync and player 2's after, both with their first update.
- `CH_FX_INTENSITY` is the dancer's A_SCALE (disasm `0x800322c0..0x800322d8`: one register stored to `+0x43a8`, `+0x43ac`, `+0x43b0`, `+0x43b8`, `+0x43bc` = `0x800322d4` and `+0x43c0` = `0x800322d8`): 128 for HEAT, 131 for KERY, 128 for HAM, 132 for FRIE (`0x80055950` by dancer id), and / 8 on stage 11 with the rest of the scale words. The ring radii scale with it; the sparks' radii (`0x348`, `0x280`...) are fixed world units.
- Kind 0x66 is the rise with variant 7 (`fx_start` writes `+0x473c = 7`): the particles grow `4 * dt` a frame (variant 0: `2 * dt`) and draw cell `[frame]` of the table `fx_rise_init` writes at `+0x46f0` (`(0x18, 0x48)`, `(0x30, 0x48)`, `(0x48, 0x48)` 24 x 24, `(0, 0x58)` 24 x 24, `(0, 0x60)`, `(0x18, 0x60)` 24 x 32, `(0x48, 0x60)` 16 x 32, `(0, 0x70)` 24 x 24) with palette row 7. Replayed on PINK's capture (47 frames).
- The effect follows the dancer: a spark's position is computed from the root of its frame. The engine copies the dancer's `pos` (CH_ROOT_POS) into the effect before each frame (`bust_battle_tick`). The replays load each frame's root, so they do not exercise this.
- A wide frame: the effects' sprites and rings (`hud_art.c`) and the attacks' projected corners (`battle_setup.c` `attack_project`) must not add the wide frame's origin (`(view_w - 512) / 2`) to a projected x, because the perspective projection already carries it (`view.h` `x_shift`; it centres on `view_w / 2`). The attacks project into the console's 512 and add the origin once, as their screen-space quads do.
- `fx_start` writes only the fields its init names; the records keep the previous effect's other words. In particular `fx_burst_init` clears record 0's `+0x38`, not record 1's stage timer `+0x38`, so a burst's first stage starts from whatever the previous effect left there (36 in the capture).
- Record 9's first `0x40` bytes are the sprite cell table (`+0x46f0`, eight `{u, v, w, h}`; a burst's cell 0 is `(0x58, 0x60, 0x30, 0x30)`); only its last three words (kind, stage, count) are effect state.
- The spark records hold their positions (`x`, `y` at `+0`, `+4`, written by `fx_spark_position` every update, following the root of the frame).

## Sparks and rings

Kinds 2 (variant 0), 4, 5, 6, 7, 8 (kind 4 is the ring alone, `fx_ring_fade`; kind 5 the ring `fx_ring_fade2` and five sparks). Each spark is the 48 x 48 star cell `(0x58, 0x60)` of `kyotu00`'s page (the sheet of `.claude/docs/mechanics/FrontEnd.md`) with `kyotu12` palette row 6, an additive billboard (`abr 2` = mode 1), `r = g = b` = its brightness 0..0x80, on a circle of `radius` world units around the dancer's world position (`CH_ROOT_POS`) in the plane facing the camera: `x = cos(angle + jitter) * radius >> 12 + origin_x`, `y = sin(...) * radius >> 12 + root.y`, `z = root.z`. The billboard's half-size is `w * scale * 0x20 / 5 / otz` by `h * scale * 4 / otz` with `otz` = view depth / 4 (`billboard_core`).

- Kind 6: sparks start at radius `0x348`, shrink `0x18` a frame and fade.
- Kinds 7 / 8: sparks 1..8 (`fx_spark_angles`: axis and diagonal angle tables with the original's partial swap, radius `0x348 / 0x488 / 0x528`) converge by `0x28` (kind 7) or `0x30` (kind 8) a frame while fading and shrinking. Then kind 7 re-seeds five sparks on the fifths of a turn (`0x280` out) which fade in and out, and kind 8 grows and shrinks a glow at the dancer and re-seeds eight (`0x280` / `0x320` out).

The effect ends when its last spark has faded out. It runs once per game frame (2 ticks, `dt` = 2) and draws from the game's `rand()` (`Random.md`).

## Kind 3 (a flash) is unreachable

Read from the disassembly and the EXE's table. The three `fx_start` callers pass `combo + 1` when the combo is at least 3 (`0x8002247c`: kinds 4 and up), `combo + 5` when it is at least 2 (`0x80022a58`: 7 and up), and, for a landed attack (`0x8002268c`), byte 1 of the record `0x80054fcc[attack_param]` where `attack_param` (PlayerState `+0x12`, `0x800687c2 + p * 0x14`) is the attacker's move set (the dancer id) and GAS (9) skips the call. By dancer: HEAT 1, STRI 1, FRIE 1, HAM 1, KERY 2, SYOW 1, PINK 0x66, KITY 2, HIRO 2, KAPO and ROBO 0xff (none), PET 1, SHOP 1.

No dancer and no stage starts kind 3; `fx_flash_*` is dead code (one sprite at the dancer, cell `(0, 0x48, 0x10, 0x10)`, row 12, additive, growing `0x32` and fading `0x10` a frame). So the hit's effect on the attacked dancer is the orbit (kind 1), KERY's, KITY's and HIRO's the rising puffs (kind 2), PINK's kind 0x66.

## Kind 2 (variant 0)

`combo + 1` = 2: the rising puffs (the level-up cue 0x20 is played by the rules). Eight particles with cell `(0x60, 0x40, 0x20, 0x18)`, `kyotu10` palette row 0, rising `0x20` a frame from the floor while turning (`+-100` a frame) and spreading `0x10` a frame, opaque until age `0x1e` then additive and fading `8` a frame, plus a second layer (row 13, blend 3: subtractive) from age `0x18`; `count = timer / 6` activates them.

## Kind 1 (orbit)

Eight sprites circle the head-top anchor (`fx_orbit_update` `0x8001aa2c`): four birds (the even ones) and four stars.

- The anchor (disasm `0x8001a964`, `0x8001aa50`): the head node's (`+0x36f2`) world translation (node `+0x54 / +0x58 / +0x5c`, node `n` at `CharStruct + n * 0x100`) plus twice column 1 of its matrix (`+0x42 / +0x48 / +0x4e`), read again every frame. The init places every sprite at it, writes the three cells `(0x28 / 0x38 / 0x48, 0x38, 16, 16)` at `+0x46f0` and clears `+0x474c` / `+0x474e` (the voice), not the timer `+0x4740`, which the update advances by `dt` like the rise's.
- The effect ends when sprite 7's shade (`+0x4444 + 7 * 0x4c + 0x20`) is 0.
- Sound (decomp `0x8001aa2c`): in the draw loop, while the voice flag `fx + 0x474e` is 0, `sfx_play(0xe)` and the voice id is kept at `+0x474c`, flag 1; when that voice's entry in the voice table (`0x80077598 + id * 8`) reads `-1` (free) the flag clears, so cue `0x0e` (`JOCYUS_E` sound 6 = VAG 7, 3948 samples at 12375 Hz) repeats for the orbit's whole life.
- Palettes: `kyotu10`'s rows ("Every effect sprite" above). The even sprites (the birds, cells 0 and 1 by `frame`) take row 6 (`clut + 0x180`), a ramp from pale yellow through orange to red with a black outline; the odd sprites (the stars, cell 2) take row `table[frame]` (`0x80051c30` = 8, 9, 10, 11, 10, 9), four one-colour rows from yellow to pale yellow, so a star twinkles; from age `0x18` each sprite has a second quad with row 13 (`+ 0x340`, all white) and blend 3 (subtractive), linked after it and therefore drawn before it (the bin draws its newest first): the sprite's shape cut out of the picture under it, visible as the sprite turns additive and fades from age `0x50`.
- The mirror: an even sprite is drawn with `0x80036288` (u mirrored: `u + w - 1` on the left) when the dot product of its movement this frame (old position less new, range-reduced by `0x80019e58`) with row 0 of the camera matrix is negative, so a bird faces the way it flies; the odd sprites never are.
- Checked against the real game (`tools/trace/battle_dump.lua` with `BD_FX=1:35`, a hit on player 2 on HAM's and KERY's stages, the GPU dump read with `tools/overlay/ot_packets.py --gpudump`): per orbit frame four FT4 with CLUT (976, 70) and page (512, 256), four with CLUT (976, 72..75), eight with CLUT (976, 77) and ABR 2 each drawn right before its sprite, the u of the birds flying right mirrored (`55..40`).
- Engine: `bust_fx_sprite.pal` and `.move` (`game/fx.h`), `bust_hud_art.tex_fx` and `bust_hud_art_draw_fx` (`app/hud_art.c`: the list drawn last first); `tests/test_fx.c`, `tests/test_hud_art.c` (the palettes' VRAM places against the frozen RAM's CLUT words). The engine's page holds the 16 rows the real VRAM has at (976, 64).

## The kind-10 couple's second body has no effects

`fx_start` has three callers, all in the EXE (`0x8002247c`, `0x8002268c`, `0x80022a58`; no overlay calls it), and each passes `*(0x800693e8 + p x 8)`, the main dancer's slot. The partner's CharStruct does run `fx_dispatch` (the per-CharStruct draw `0x80031138` ends with it), but nothing sets its kind.

## The ring

`fx_ring_draw` draws a 16-triangle gouraud fan around the anchor, centre colour = the ring record `(r, g, b)` (kind 6: green and blue; kind 7: green; kind 8: red and green, yellow), rim black, additive; screen radius `radius / otz` pixels (otz = view depth / 4, only drawn for `otz` in `[0x60, 0x1060)`), x squeezed by 512 / 320. `radius = CH_FX_INTENSITY * 300 / 400 / 500 / 600` for kinds 4 / 5 / 6 / 7 and 8 (`0x8001b390`; intensity above). The couple shift (`-/+0x100`, `-/+0x20` on stage 11) applies for dancer 10.
