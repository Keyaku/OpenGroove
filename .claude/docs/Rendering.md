# Rendering: projection, ordering, camera, floor, lighting and shadow

How the original draws a frame, as read from the EXE and checked against the frozen battle RAM (`proprietary/re/SCES01313_battle_ram.bin`) and the validated GTE in `tools/stage/emu_floor.py`: the GTE projection, the depth and ordering table, the transform chain, the camera, the floor and sky, the light pass, the depth fog, the shadow, and the matrix chain of the stage. The C reconstruction is in `engine/`; `engine/README.md` and `.claude/docs/engine/ARCHITECTURE.md` describe its organisation.

Addresses are EXE virtual addresses (load `0x80010000`; file offset `= vaddr - 0x80010000 + 0x800`).

## The GTE projection

The engine projects with the PS1's Geometry Transformation Engine. The arithmetic, from the emulator's own GTE (732/732 samples agree):

```
mac = (TR * 0x1000 + R * v) >> 12      R = row-major 3x3 s16, TR = 3x s32
div = min(((H * 0x20000) / SZ3 + 1) / 2, 0x1ffff)     the UNR reciprocal
sx  = ((256 << 16) + IR1 * div) >> 16
sy  = ((128 << 16) + IR2 * div) >> 16
```

`H` is the screen distance `gte_h` (384 by default; a camera-path section sets it per shot, "The camera path"), the same for the mesh and for the stage overlay's environment.

Three details are load-bearing:

- The divide is a reciprocal approximation, not a division. `div` is a 17-bit (at most `0x1ffff`) approximation of `H * 0x10000 / SZ3`; the screen coordinate is then `(OFX << 16 + IR * div) >> 16`.
- The result saturates to the 12-bit signed range `[-1024, 1023]`. A point past the edge clamps, it does not wrap; this is visible on the stage floor's far corners.
- The screen is 512×256, not 320×240. `OFX = 256` is the centre of a 512-wide display and `OFY = 128` the centre of 256 lines. Read from RAM (battle, loading screen and Dance View captures alike): DISPENV `0x800674c0` = disp (0, 0, 512, 256), screen (0, 16, 0, 256); the second at `0x800674d4` = disp (0, 256, 512, 256); DRAWENV clips `0x80067464` (0, 0, 512, 256) and `0x80067408` (0, 256, 512, 256) (`SetDefDispEnv` / `SetDefDrawEnv` in `decomp/b_8001be08.md`). The colour is 15-bit with the GPU's dither: in the battle both DISPENVs have `isrgb24` 0, both DRAWENVs `dtd` 1, and their draw mode word is `0xe100060a` (bit 9, the dither, set). Rows 240–255 of a battle frame hold stage pixels, and the level plates reach row 242 (y `0xd7` + `0x1b`). At 4:3 a pixel is (4/3)/(512/256) = 2/3 as wide as tall. The engine's live prims reach x = 411, which a 320-wide screen cannot show. Inferred: the movies (320×240 STR frames) are centred with 8 black rows above and below (the movie player's display setup is unread).

The GTE's screen constants come from `SetGeomOffset` (`0x8004b390`) and `SetGeomScreen` (`0x8004b3b0`). OFX = 256, OFY = 128: the only `SetGeomOffset` caller passes `(0x100, 0x80)` (`0x80034a68`: `addiu a0, zero, 0x100`, then the `jal 0x8004b390`).

H is `gte_h` for everything. The game's only runtime `SetGeomScreen` call (`0x800348a8` → `0x8004b3b0`) passes `*0x80077538`, the camera director's `gte_h` (0x180 = 384 unless a camera-path section overrides it). Evidence for 384: the real floor packets of a HEAT-vs-HIRO dump (92 / 92 tiles) and the frozen FRIE RAM (224 / 224) project exactly at 384 and not at 256 (1 / 224); HIRO's screen cells measure 301 x 122 px in the real frame against 201 x 81 at 256 (ratio 1.5 = 384 / 256); on the mesh, 616 / 1133 stage vertices land exactly on a prim corner at 384 against about 30 at 256 (the rest belong to live-animated props whose `node+0x6c` matrices are from a different frame than their prim pools), and the character mesh has a sharp optimum at 384 (110 hits against 59 for the neighbouring values). `tools/stage/emu_floor.py` seeds its GTE with `GTE_H` = 384 (`EMU_GTE_H` overrides it).

The engine implements this as a pluggable projection (`engine/src/app/projection.c`): `bust_projection_original()` is the code above for the mesh and `bust_projection_overlay()` the environment's variant (the same arithmetic with IR1 / IR2 saturated to s16 before narrowing and SZ3 clamped to 0xffff, `tests/test_projection.c`), both at the scene's H, which `app/battle_setup.c` `camdir_publish` takes from the camera director's `gte_h`; `bust_projection_perspective()` is the portable alternative for a target that is not the original. The renderer never projects, the scene does, so they are interchangeable.

## The depth and the ordering

The PS1 has no Z buffer. The hardware's transform unit produces a fixed-point 16-bit depth alongside the screen coordinates, and the ordering table buckets on it:

```
SZ  = the GTE's raw SZ (MAC3 saturated to [0, 0xffff])     ZSF3 = 0x155 (GTE init @0x8004a588), used only by AVSZ3
bucket = (OTZ_A + OTZ_C) >> 3                    the sum of two vertices' depths
```

`SZ` grows with distance: a nearer point has a smaller value. The hardware walks the ordering table from the far end to the near one, so a farther polygon has a larger bucket index.

The engine reproduces this: the projection's depth is the same 16-bit `SZ`, and the renderer inverts the average to get its sort key, so a larger key is nearer and the nearest primitive is painted last. A depth that grows toward the viewer silently reverses the draw order, which shows up as the floor covering the dancers or the sky covering the stage.

### The ordering table

The 3D ordering table is a 4096-entry reversed OT (`ClearOTagR(ot, 0x1000)` at `0x800348f0`; the tail `ot + 0x3ffc` is the frame's OT). It is a linked list of 4096 tags, walked from bin 4095 down: `ClearOTagR` links each entry to the next lower one, and every packer inserts its packet at its bin's head (`sw t4, (t8)` after copying the old head into the tag).

The bucket index is a sum of two per-vertex Z values, shifted right by 3, not a 16-bit per-poly average. From the flat-quad packer `prim_pack_hdr_f4_col` (`0x8002fc00`, lines `0x8002fcac..0x8002fccc`; the triangle packers, e.g. `pack_gt3` `0x8002eaf4`, sum vertices B and C, index bytes 1 and 2, at `0x8002ebb4..0x8002ebcc`):

```
addu t4, t0, t5      ; t0 = the OTZ table, t5 = vertex A
lw   t8, (t4)        ; OTZ_A
addu t4, t0, t7      ; vertex C
lw   t9, (t4)        ; OTZ_C
addu t8, t8, t9
srl  t8, t8, 3       ; >> 3
sll  t8, t8, 2       ; the bucket stride
addu t8, t8, t2      ; + the OT base
```

The per-vertex Z comes from the GTE's `SZ` outputs. Backface culling is `NCLIP` (`0x8002fc6c`), skipping the prim when the result is ≤ 0 (`mfc2 v0,MAC0` at `0x8002fc78`, `blez` to `0x8002fce4`).

No near-plane clip (disassembly of `0x8002fc2c`–`0x8002fce4`): the packer does nothing but the NCLIP test and the OT bucket sum; a vertex at or behind the camera is handled only by the GTE's saturation (SZ clamps to 0, the divide to `0x1ffff`, IR1/IR2 to s16, SX/SY to ±1024). The polygons that straddle the camera are then removed by the GPU's own size rule (a polygon with vertices more than 1023 apart in x or 511 in y is not drawn; inferred from psx-spx, not read from this EXE), which the engine applies in `bust_gfx_submit`.

### The OT bucket and its ties

A mesh face (dancer or stage) sorts on the bucket of its packer's two corners, not of every corner: a triangle on its record's index bytes 1 and 2, a quad on bytes 1 and 3 (the rule in `decomp/d_80029fb0.md`, read at `0x8002f098`: `t5` / `t7` are bytes 1 / 3 of the index word, `v1` its byte 0). The mean of every corner would put a large roof triangle nearer than a hand just over it (ROBO).

The bucket is `(SZa + SZc) >> 3`, one bucket per 4 SZ of the mean. The engine sorts on the corners' raw SZ (`bust_projected.sz`, `bust_poly.sort_depth` as a float in depth units, the decal one bucket nearer), not on `SZ x 0x155 >> 12` (one unit per 12 SZ), which is three times coarser. A bucket's packets are drawn in the reverse of their linking (each `AddPrim` at the bucket's head), so each mesh's faces are emitted last first and a tie draws the later-linked face first. The bin's `>> 3` itself is not modelled (full precision).

`tools/stage/ot_order_check.py` counts overlapping pairs of stage faces and of the stage scripts' sprites (matched by their corners, pairs whose screen boxes overlap) that the engine draws in the other order than the real frame, at the RAM's camera (`--preset original`). A RAM dump at a vsync holds two ordering tables, the frame shown and the frame being built (the pending-OT words `0x80067508` and `0x8006750c`); the camera in RAM is the second's, and the tool takes the table that matches more. On a KAPO battle: frame 420 (the intro's look at the sky) 2 of 912 pairs, frame 450 0 of 943, 500 1 of 1276, 1000 2 of 1302 (frames 400 and 600: the panels swung elsewhere, no faces matched).

### The faces' base and a sprite's slot

`draw_frame` links every mesh face from `ot - 0x180`: slot `bucket - 0x60` of the frame's table (`ot_head`, `*0x8007753c`, the table's first slot). The sprite builders (`decomp/f_8003586c.md`) link at `ot[otz - 0x60]` of the table they are given, and an overlay gives them the frame's table or one a number of slots back. So a sprite on the frame's own table sorts as a face of its depth does, and one given the table n slots back sits n slots nearer than such a face.

The engine sorts a face on its bucket without the base, so a slot of the table is `0x60` slots farther among the engine's faces: a set's `bins` (`engine/CONTENT.md` "bins", the slots below the otz in the table) are `bins - 0x60` slots nearer than a face (`engine/src/script/objects.c` `nearer_bins`, `OT_FACE_BASE`), and `depth = "ot"` is the slot plus `0x60`. STRI's sorted floor follows the same rule ("STRI's floor is depth-sorted").

Read on the real game (`tools/trace/battle_dump.lua`, `BD_STAGE=3`, the RAM at battle frame 600: eye (131, 1024, 4634), target (0, 791, -1955)), with `tools/stage/ot_order_check.py`: 498 stage faces matched by their corners, the engine's key less the real bin 91..96 (median 94: `0x60` less the key's `0x155 / 4096` against `1 / 12`); HAM's four stand sprites (`piece_stack.lua`, linked at `otz - 0x80`: real bins 2157, 2146, 2145, 2131) one or two slots from where the engine puts them, and 10 of 1475 overlapping pairs in the other order, all ties. The left tray's cup (bin 2157) is drawn before the tray's front rim (bins 2136..2142) and after its back (2186..2239): the rim hides the cup's lowest rows.

Seams: at battle frame 1000's camera, the engine's ORIGINAL frame against the real VRAM frame, counting one-pixel dark cracks (a pixel 120 darker than both neighbours on one axis) outside the dancers: 139 only in the engine, 170 only in the real frame, 119 in both. The original's own cracks are as many as the engine's.

### Layers

The two-corner bucket also orders the parts of one object wrongly from some views, in the original itself. HAM's bins: a bin is a body (stage node 22 / 24), a flap that swings (23 / 25), a lid (27 / 28) and one dark quad inside it (35 / 34, slot `0xae`, packer `prim_pack_f4`), which stands about 230 units behind the front and which the flap swings through. Seen from above, the dark quad's bucket is nearer than those of the front's lower faces, so it is linked after them and painted over them.

Read on the real game (`tools/trace/battle_dump.lua`, `BD_STAGE=3`, the RAM at battle frame 525, the intro's flight: eye (2300, 2106, 3823), target (-327, 1109, -1544); the ordering table walked from `0x80067508`): the right bin's dark quad is in bin 1736, the front's side pair (`0x9e`) in 1747 and its lower triangle pair (`0x9c`) in 1753, both drawn before the quad, which covers 138 and 46 pixels of them; the left bin's the same (9 and 24 pixels). The engine at that camera (`--cam`, the PS1 type) has the same faces in the same order with the same overlaps (buckets 1830 against 1841 and 1847, the offset the ordering-table base's), and `tools/stage/ot_order_check.py` on that frame matches 477 stage faces by their corners: 10 of 1759 overlapping pairs in the other order, all ties.

Over 102 views of a bin from 1500 and 3500 units (three heights, 160 degrees around), the faces of a bin painted against their true depth cover up to 3 % of the 512-wide picture, under both projections. The float projection's SZ differs from the integer chain's by a unit on some vertices, so the two projections disagree on pairs a bucket apart (38 of the 102 views have such a pair on a bin); neither is the better order.

The engine's REFINED depth corrects it (`engine/SETTINGS.md` "DEPTH: REFINED"): a depth test among the scene's mesh faces under the float projection, and a stage's layers (data/stages `[layer]`: HAM's two bins) for a part that passes through another. The sort alone is the original's order.

### ROBO's P1 against the rooftop

The original also draws P1's feet below ROBO's roof. P1's placement on stage 11 equals the real game's (`A_XFORM_T` (-1488, 1000, -1478), `A_POS` y 1092..1097 against the real 1089..1097), the feet do not sink (the real P1's lowest node, 7, at world y 1004 against the engine's 1013..1020), and the OT order matches: from below the roof the faces are back-facing and dropped in both games, and the software renderer never paints a dancer pixel over a nearer stage pixel.

At battle frame 1000 of a FRIE-as-P1 ROBO battle (the RAM's eye (-2496, 2416, 2283), target (-616, 837, -545), roll 0; the engine at that camera puts P1 where the real `A_POS` projects, (73, 93)), the real ordering table (walked from the pending-OT word `0x80067508`, the bucket = the tag's index in its 4096-entry table) links P1's faces (CLUT rows 1..5) from bucket 873 and the roof's tiles (stage node 37, CLUT (960, 32)) at buckets 875..1062 among them. Tiles drawn after P1's first face cover its lower part, as the engine's do (3..8 of P1's about 80 pixels). Node 37's walkable top is at y 999.4 and P1's lowest vertex at 998.4 (the real foot node 7 at y 1005, its soles under it): the feet are a unit under the roof in both games. On ROBO's stage (type 11) the stage draw (`0x80037af8`) adds 0x90 to the OT head `*0x8007753c` before drawing the stage nodes (`0x80037d04..0x80037d2c`) and takes it off afterwards (`0x80037dd0..0x80037df8`), so the stage's faces are linked from `ot - 0x180 + 0x90` (0x3c bins nearer) and the dancers' from `ot - 0x180`: at an equal depth a stage face sorts 0x24 bins (0x90 of the mean SZ) farther than a dancer's face. The capture confirms it: at that frame each of the 586 stage faces matched by its corners is linked 0x3a..0x3c buckets nearer than the engine's bucket of its corners (the dancers' 0x60), and 0x5e..0x60 nearer with the engine's shift. The engine sorts a stage's faces `stage_depth` buckets farther (data/stages, ROBO's 0x24; `scene.c` on the CPU and the GPU mesh paths alike, `tests/test_stage_depth.c`, ROBO in `test_gpu_mesh.c`). ROBO's grid floor goes to the far buckets `4095 - tile[+0x1e]` (`0x801e1da0`), as the engine draws it.

## The transform chain

```
node+0x6c = VIEW x node+0x2c
```

`VIEW` is the matrix at `0x80061410`. `node+0x2c` is the hierarchy accumulant: the root's `s5` placement with each child's local matrix composed down the chain. `node+0x6c` is the matrix the render walker loads into the GTE.

Matrix layout in RAM (libgte `MATRIX`): 9× s16 rotation at +0x00, 2 bytes pad, 3× s32 translation at +0x14 (0x20 bytes total).

`VIEW` = `R = diag(6150, -4096, -4096)`, `T = (0, 752, 4000)` in the neutral capture. The X scale 6150 is the engine's normalised 1.5× stretch, not an exact 1.5 (`1.5 * 4096 = 6144`); the 6/4096 difference is about a pixel at the screen edge.

The 0.375 downscale applies to the root's rotation as well as its translation. The stage's RAM root matrices have `R = diag(1536)`: a root whose own scale field is 4096 lands at 1536; the scale array supplies 0.375 for both.

The stage set and the dancers stand on the y = 0 plane. With `VIEW` undone, the stage set's lowest point is y = 0 and the dancer's feet are at y ≈ 0. The stage's roots sit at y = 4607: those are the tops of the treehouse stilts, not the ground.

### The stage's integer matrix chain

The stage draw (`0x80037d4c..0x80037db4`) walks the stage with `0x8002dfa0` → `0x8002dd20` only on stage type 1 (STRI, `0x80037d78`). Every other stage is posed by `pose_children_local_lit` `0x800169a8` (`jal` at `0x80037d8c`) and drawn by `0x8002dce8` → `0x8002dc08` (type-1 nodes only). `0x800169a8` uses the local matrix `*(node+0x28)` as stored (no `RotMatrix` of the euler, no copy of `node+0x18..0x20` into its translation) and scales with `0x800168f4`; the rest of the chain is the same. For the overlays' moving parts the overlay rebuilds `*(node + 0x28)` itself (KAPO `f_801e2d68`). `fcn.8002dd20` (STRI's stage) per node, in integers: `local.r = RotMatrix(euler)` (0x8001dfac); the accumulated scale `s' = s_parent x scale >> 12` (per axis, `mult` / `sra 12`); `local.t = trs.t x s_parent >> 12`; `node+0x2c = CompMatrix(s5, local)`, then `ScaleMatrix(node+0x2c, s')` (0x8001e1c4: column j x s[j] >> 12 through GPF, IR0 = s[j]); `node+0x6c = CompMatrix(VIEW 0x80061410, node+0x2c)`. Siblings get the same `s5` / scale; children get the composition before the ScaleMatrix (sp+0x30) and `s'`. `CompMatrix` (0x8004acc0) is MVMVA with sf 1, lm 0 (command 0x4a486012): `r = sat16((a.r x b.r) >> 12)` per column, `t = ((a.r x (s16)b.t) >> 12) + a.t` (the right matrix's translation enters as s16: `lhu` / `lh` of each word). The loader's seed for a root: identity, `t = root translation x 1536 / 4096` truncated towards zero (a floor is 1 off on every negative root), scale 1536.

`engine/src/model/model.c` `compute_world` builds `gworld` this way and `engine/tests/test_stage_chain.c` matches all 24 static FRIE stage nodes' `node+0x2c` in the frozen battle RAM word for word (nodes 20..22 rock with the wind). The engine draws a stage's rest nodes through `CompMatrix(round(view), gworld)` under the ORIGINAL projection (`bust_scene.gte_chain`); scripted poses stay float (their words are not the original's, and the GTE's floors on float worlds split mirrored pieces). The float-to-integer step rounds (`projection.c` `orig_mac`, `lrintf`): truncating makes a word meant to be 4096 or 2896 one less on one node and not on its mirror, and two own vertices meant to meet (KAPO stage nodes 17 / 20, local x +2786 / -2786: mirrored panels) then project one pixel apart.

Seams. The original's own arithmetic does not make all shared corners meet: in a KAPO battle the mirrored panels 17 / 20's real `node+0x6c` put their shared corner at MAC x -6137 / -6138, z 4245 / 4243 (the same pixel in that frame only by rounding), and the real VRAM frame at battle frame 1500 has no comparable runs of clear colour between drawn pixels (its runs are a fixed texture strip at x 28..49, at most 12 rows). VIEW is the original's integers (see "The builder in integers"), so the stage's rest nodes draw through the original's own matrix words; a float look-at instead puts 35..47 % of the corners a pixel off on the moving intro cameras (exact on the on-axis one), which parts neighbouring pieces.

KAPO's door panels, when the overlay swings them (`f_801e2d68`: per panel `RotMatrix` `0x8001dfac` of the node's euler into its local `*(node + 0x28)`, then `RotMatrixX` `0x8004c0d0`, which turns rows 1 / 2 as the roll turns 0 / 1), go through the same chain (`model.c` `bust_mesh_gte_hinge_x`; also HAM's arms, the same rebuild; SYOW's reparented swing stays float). Checked on KAPO battles (stage 10, frames 400..1300, and the doors with the score tier poked to 2, frames 730..1000, `BUST_FORCE_TIER=2`): at each frame's RAM camera (`--cam`), every corner of every drawn stage face in the engine's `BUST_POLY_DUMP` is a corner of the real frame's GPU packets (164..526 corners a frame, 100 %). `test_stage_chain` (`BUST_DOORS_RAM`) matches the panels' `node + 0x2c` word for word at angles 240, 480 and 800. The original builds a node's matrix only for a node it draws (out-of-view nodes keep stale or never-written words). Any crack left under ORIGINAL is the original's own (as panels 17 / 20 above); ENHANCED (float, sub-pixel) is the crack-free path.

## The camera

The camera matrix at `0x80061440` holds the look-at rotation and the eye. Its form, derived from the RAM and checked 6/6 against the emulator's floor pass:

- The rows are (right, up, forward).
- `right = up x fwd`, `up = fwd x right`.
- The world is Y-up (floor y = 0, eye y = 752, heads ~1200). The camera matrix's second row is `−up`, because the PS1 screen's y grows downwards: the rows are (right, −up, forward). The RAM's world matrices (`node+0x2c`, no flip) confirm Y-up.
- The translation is `TR = −R·eye`, which makes the GTE's depth term `fwd · (v − eye)`.

`VIEW` is the same rotation with the X stretch. The camera builder (`0x80016cf4`) writes both: it negates the eye into TR, builds the look-at from the angle triple at `0x80061468`, applies the roll scalar at `0x80061490` via `0x8004c410`, then copies the camera's rotation words into `VIEW` and scales `VIEW`'s rows with GPF by `{0x1806, 0x1000, 0x1000}` / 4096; all of row 0 and `VIEW.t.x` take the `0x1806/4096` factor. The NTSC-U build uses `0x199a` (1.6) for both, with 240 display lines (`decomp/ntsc.md`). Engine: `app/camera.c` `orig_build`; `tests/test_camera_oracle.c` includes an off-axis camera.

### The builder in integers

`camera_matrix_build` takes the angle triple of `camera_angles_update` (`0x80016c3c`): `{-ratan2(dy, SquareRoot0(dx^2 + dz^2)), 0x400 - ratan2(dz, dx), 0x800}` for `d = target - eye`. `0x8004bbb0` is libgte's RotMatrix, not the EXE's own `0x8001dfac`: `Rx x Ry x Rz` from the word table `0x8005c8f8` (per angle `s16 sin, s16 cos`, the values of `bust_sin` / `bust_cos`; a negative angle reads its magnitude's entry, the sine negated), every product a 32-bit `multu` then `sra 12`, a negated element being the product negated before the shift (`m01 = -(sz cy) >> 12`, `m12 = -(cy sx) >> 12`), the compound ones `(sz cx >> 12) - (((cz (-sy)) >> 12) sx >> 12)` and so on. The roll (`0x8004c410`, 4096 a turn) turns rows 0 / 1 about z: `row0 = (c row0 - s row1) >> 12`, `row1 = (s row0 + c row1) >> 12`, one shift per sum. `T = ApplyMatrixLV(R, -eye)` (`0x8004ae20`): each component split by magnitude into `>> 15` and `& 0x7fff` (the sign carried by both), MVMVA `0x4a41e012` (sf 0) on the high parts times 8 plus MVMVA `0x4a49e012` (sf 1) on the low ones. Then rows x `{0x1806, 0x1000, 0x1000} >> 12` and `T.x x 0x1806 / 0x1000` (towards zero).

`tests/test_camera_oracle.c` (`BUST_CAMERA_RAMS`) reproduces VIEW word for word from the RAM's eye, target and roll on 42 battle frames (ROBO, SYOW, GAS and KERY battles and the frozen battle RAM; rolls 148 and 171 among them). Engine: `camera.c` `bust_camera_gte_view`, used under the ORIGINAL projection (`bust_camera_impl.gte`); ENHANCED and the plain look-at stay float.

The battle camera stays out of the mesh chain. The RAM's stage node matrices reproduce `VIEW × node+0x2c` exactly, so the camera matrix `0x80061440` does not enter the mesh transform. It drives the overlays' panorama (FRIE `0x801e3644`, HAM, HEAT, KAPO, KITY, ROBO, SYOW, HIRO `0x801e41a0`); the floor is drawn through VIEW (`0x80061410`) like the meshes (FRIE `0x801e19c8..0x801e19dc`, GAS `0x801e1b2c`).

### The camera path

The stage's camera-path bin is a list of sections `{u32 size}{u16 count}{u16 flags}` + `count` records. `flags >> 14` (`0x80016f3c..0x800170c4`) selects the record: 0 = eye (s16 x3, 6 bytes), 1 = eye + target (12), 2 = eye + roll (8), 3 = eye + target + roll (14). In modes 0 and 2 (bit 14 clear) a fixed target (s16 x3) follows `{count, flags}` (`0x80016f54..0x80016f78`, stored to `0x800613f0`) and the records hold no target. With bit 15 set each record ends with an s16 roll stored to `0x80061490` (`0x800170c4`); clear, the roll is 0 (`0x80016fd4`). `flags & 0xfff` = the projection distance H for the shot → `gte_h` `0x80077538` (0 → 0x180 = 384; stored at `0x80016f2c`; `gfx_state_init` sets 0x180 and the frame set-up `0x800348a8` passes it to `SetGeomScreen` every frame). It is not a rate: the path's rate is `(count << 12) / duration` (`mechanics/Camera.md`). Engine: `bust_projection` (`app/projection.h`) carries the frame's H, set from the camera director.

The records are in the world's own units, not scaled by 0.375. In the battle RAM the camera at `0x80061470` (eye) and `0x800613f0` (target), both s32 triples, are `(0, 752, 4000)` and `(0, 752, 0)`, the size of the path's records (radius 4135..5205), and the engine's look-at fed them reproduces `VIEW` at `0x80061410` and, applied to the WorkCel placements, the RAM's `node+0x6c` translations (p1 root `(-1284, -13, 3705)`) (`engine/tests/test_camera_oracle.c`). The 0.375 belongs to the stage mesh's root only (`node+0x2c` R = `diag(1536)`). FRIE's first record is `eye = (-11, 2314, -4135)`, `target = (0, 2265, 0)`; its last is `eye = (-15, 1116, 5205)`, `target = (0, 912, 0)` (one section, 150 records, mode 1: 12-byte records). The RAM capture's camera is not on the path (y = 752): it is another camera mode.

### Winding

The original culls every mesh face the same way: dancer and stage faces go through the same `draw_frame` packers (e.g. `0x8002fc80`, `0x8002eb70`, `0x8002f118`), each keeping a face when NCLIP of the corners (index bytes 1, 2, 3, in that order) is positive. A difference in winding between the two meshes can only come from the corner order an extraction stores. Rendering either mesh double-sided paints the inside faces over the front ones.

## The floor and the sky

Neither is on disc. The stage overlay builds the floor at runtime as a grid of textured quads on the y = 0 plane, world-fixed.

- The grid is `2 * extent / step` tiles across, and the plane spans ±extent (all twelve floor draws are grids of the same structure: x lines from `-extent` by `step`, rows by the same step, tiles in column-major runs of 0x28; `decomp/overlay_stages.md`).
- The tile pattern is the overlay's own function; the maps are recovered by running the overlay and reading the tiles' UV windows.
- The setup writes every tile's POLY_FT4, drawn in a frame or not, into one run of packets 0x28 bytes apart: the tiles in the table's order (index `row * cols + col`, a row a line of z), then the same again for the other draw buffer. ROBO's run is at `0x800d0dcc`, 722 packets for its 19 x 19 grid of 361 tiles. Its windows are turned and mirrored from tile to tile (crossings, kerbs and lamp pools at several orientations on the same street); every one of the 722 packets holds the extracted table's (u, v) at each corner and its CLUT row, and a frame's 139 drawn tiles match in screen corners, (u, v), row, colour (0x555b52 under the stage light) and bin (`tests/test_floor.c` `check_grid`, `check_stage`, with a RAM dump of a battle on ROBO's stage).
- The terrain page and its palette row are per stage.

The 64×64 window grid is four columns across the 256-wide page: `u = (t % 4) * 64`, `v = (t / 4) * 64`.

| Stage | step | extent | grid | terrain TIM | palette row | tile map |
|---|---|---|---|---|---|---|
| FRIE | 512 | 6656 | 26×26 | 0 (e2) | 0 | yes |
| HAM | 524 | 5240 | 20×20 | 0 (e2) | 2 | yes |
| KERY | 640 | 6400 | 20×20 | 0 (e2) | 1 | yes |
| SYOW | 640 | 6400 | 20×20 | 0 (e2) | 2 | yes |
| PINK | 736 | 7360 | 20×20 | 1 (e3) | 10 | yes |
| GAS | 736 | 7360 | 20×20 | 1 (e3) | 3 | yes |
| HIRO | 552 | 3312 | 12×12 | 1 (e3) | 11 | yes |
| KAPO | 544 | 5440 | 20×20 | 0 (e2) | 0 | yes |
| ROBO | 480 | 4560 | 19×19 | 2 (e4) | 0 | yes |
| HEAT | 848 | 8480 | 20×20 | — | — | no |
| STRI | 488 | 2928 | 12×20 | — | — | no |
| KITY | 640 | 5760 | 18×16 | — | — | no |

HEAT's floor is a 20×20 grid (step 848, ±8480; `0x801e2a58..0x801e2cb0`: 21 lines, 20 tiles a row, 20 rows, 800 tiles), STRI's 12×20 (step 488, x ±2928, z ±4880; `0x801e1ac0..0x801e1d08`; 480 tiles, the double-buffered count), KITY's 18×16 (step 640, x ±5760, z ±5120; `0x801e1abc..0x801e1d20`; 576 tiles, the double-buffered count); HEAT's 1312 prims are not its floor's. Their tile maps are not recovered (the emulator's spin-breaker in `tools/stage/emu_floor.py` hangs or emits no grid for them).

The terrain TIM and palette row come from the emulator's floor tiles: the sentinel descriptors give each TIM `clut = 0x100 + k` and `tpage = k`, and the tile's own clut/tpage give the TIM and the row offset. The tile maps are in `engine/src/model/floor_tiles.c`.

### The floor is not drawn while the camera is below it

Eleven overlays' floor draw starts with `lui r, 0x8006; lw r', 0x1474(r)` (the camera's eye y, `0x80061474`) and a `bltz r'` past the whole draw (FRIE `0x801e198c` / `0x801e1994` branch at `0x801e19c0`, HEAT `0x801e29f4` / `0x801e2a28`; also GAS, HAM, HIRO, KAPO, KERY, KITY, PINK, ROBO, SYOW); STRI's overlay has no such load.

Real game: FRIE's stage with player 1's score held at 20000 / 50000 from battle frames 400 / 1200 plays a turn cut whose eye starts at y -425 (battle frame 2439); its RAM at frame 2470 (eye y -383) links no floor tile in either OT, against 224 in the frozen battle RAM. Some of the generic turn cuts (`G_COMM_E.DFS` sections 13..20, offset by the dancer's root) go below y = 0.

Within the draw a tile is dropped when the raw GTE SZ of one corner, `SZ >> 2`, is outside `[0x60, 0x1060)`, or when all four corners lie off one screen edge (x < 0 or x >= 0x200). The tested corner: `lw 0x1b0(t0)` takes the tile's column in depth buffer 0 and the two row buffers alternate as the rows are projected (`s4 ^= 1`), so buffer 0 holds the grid's even lines, i.e. the tile's first column on the even one of its two lines. Surviving tiles go into fixed far OT bins (the packet's `+0x1e` halfword). Checked against nine real frames of FRIE's intro (battle frames 325..530): every on-screen real floor tile has its engine tile and the tile under the low camera is dropped.

Engine: the floor's `eye_above` is extracted from the overlay code (`src/extract/extract_floor.c`) and `app/scene.c` applies the eye test, the depth window and the all-off-one-side test per tile; `engine/tests/test_floor.c`, `test_extract_floor.c`.

### STRI's floor is depth-sorted

The other floors link each tile into the far bin `4095 - tile[+0x1e]` (FRIE `0x801e1be8..0x801e1c28`, `ot + 0x3ffc - 4 * tile[+0x1e]`; the frozen FRIE frame holds bins 4090..4095); HIRO's (`0x801e1b50`) and SYOW's (`0x801e1dac`) link every tile into bin 4095 (`ot + 0x3ffc`). The word is set once, by the floor build (FRIE `0x801e3424`); the extractor reads it with the tiles (`[floor_tiles]`' tenth column; HIRO's and SYOW's words are all 0, so one rule covers every grid floor), and the engine draws each tile at the floor's far depth `0xfff0 - 16 * word`, the tiles far bin first and all behind the stage's faces and in front of the panorama (`scene.c` `emit_floor`; `tests/test_floor.c`: each of the frozen FRIE frame's 224 tiles in bin `4095 - word`). Inferred: the panorama's prims in bins 4094 / 4095 share their bins with the tiles of words 1 / 0, ordered by link there; the engine draws the panorama under every tile. STRI's floor (`f_801e1a6c`, `0x801e1bb4..0x801e1ce0`) links each tile at its own depth: bin `(SZ >> 2) - 0x60` of the tested corner, plus 0x80 (`ot + 4 * bin + 0x200`), kept when that bin is below 0x1000. A STRI frame's floor tiles sit at depth 50..700, among the stage mesh's 0..1550. HEAT's and KITY's non-grid floors are not checked.

Every mesh face is linked from `draw_frame`'s base `ot - 0x180` (0x60 bins nearer), which the engine leaves out of all faces alike, while the floor's bin is absolute; so relative to the faces the floor sits at `(SZ >> 2) + 0x80`. Engine: `floor_sort = 0x80` in `engine/scripts/data/stages/stri.bdat`; `emit_floor` converts the bin to the engine's depth units, `((SZ >> 2) + floor_sort) * 4 * 0x155 >> 12` (the engine sorts by `SZ * 0x155 >> 12`, the GTE's OTZ is `0x155 * (SZ1 + SZ2 + SZ3) >> 12`, so one OT bin is 3 engine depth units). The tile carries its bin as its sort key (`bust_poly.sort_depth`) on every path, including the float projection's clipped path (`emit_view_poly`).

### The sky

The sky is a screen-space band that scrolls with the camera's yaw, mirrored below the horizon, with a row of cloud tiles above it (FRIE); the construction is in `decomp/overlay_stages.md` "The horizon panorama". FRIE's panorama is TIM 2 (entry 4) and the cloud patch TIM 3 (entry 5), the two pages the stage mesh never uses. Seven stages draw a panorama from the overlay (FRIE, HEAT, SYOW, HAM, KITY, ROBO, KAPO); STRI, KERY, PINK, HIRO and GAS have their backdrops in their meshes.

## The light pass

The game computes lighting in the GTE, at runtime. The cop2 op words, read from the EXE (the function is in bits 0–5 of the cop2 word, `sf` in bit 19):

| Address | cop2 fn | Operation |
|---|---|---|
| `0x8002e588` | `0x30` | RTPT, the vertex transform |
| `0x8002e5dc` | `0x01` | RTPS, the single-vertex variant |
| `0x8002e650` | `0x16` | NCDT, colour + depth + light |
| `0x8002e6a4` | `0x16` | NCDT, the second variant |
| `0x8002e6f8` | `0x13` | NCDS, colour + depth + light (normal matrix) |
| `0x8002e76c` / `0x8002e7ac` | `0x12` | MVMVA, the light-matrix multiply |
| `0x8002e780` / `0x8002e7c4` | `0x28` | SQR, the light attenuation |
| `0x8002e794` / `0x8002e7d8` | `0x14` | CDP, the colour dot product |
| `0x8004b400` | `0x29` | DCPL, colour interpolation |
| `0x8002fc6c` | `0x06` | NCLIP, the backface cull |

The two routines split as:

- `0x8002e54c`: the vertex transform, RTPT + RTPS, writing the screen XY and the Z.
- `0x8002e618`: the light pass, NCDT / NCDS with the light matrix (`node+0x4c`, loaded by `SetLightMatrix`), MVMVA, SQR and CDP, writing the per-vertex RGB into the shade table at `s3 + 0xb400`.

`0x8004b400` is DCPL, the GTE's colour interpolation: a helper, not the shade pass. The shade table is the `s3+0xb400` buffer the light pass fills.

The base colour is the record header's packed RGB (byte0 = R, byte1 = G, byte2 = B) of whichever normal record the per-corner `col` index lands in. The per-corner `u16` at record+4 is a normal index, not a colour.

### The arithmetic on the real game

Method: a ladder battle on stage byte 8 = HIRO (HEAT vs HIRO) in headless pcsx-redux (`PcsxRedux.md`); exec breakpoints on the light pass's cop2 ops (`tools/trace/light_probe.lua`, enabled at runtime with `PCSX.settings.emulator.Debug.Debug = true`; a breakpoint callback must `return true`, `false` deletes it) and a GTE+RAM dump at a vsync (`tools/trace/gte_dump.lua`, `tools/trace/gte_locate.py`).

- The arithmetic is exactly the GTE's `NCDS` / `NCDT` with `sf = 1, lm = 1` (`tools/trace/light_model.py` reproduces the output RGB of every first and second vertex of 119 sampled ops, byte for byte; the third vertex of an `NCDT` is stale at the breakpoint because of a load delay, not a model error): `ir = clamp(LLM . v >> 12, 0, 0x7fff)`, `ir = clamp((BK * 0x1000 + LCM . ir) >> 12, 0, 0x7fff)`, `rgb = clamp(((base << 4) * ir >> 12 + fog) >> 4, 0, 255)`, with `FC = 0` and `IR0 = 0` in these samples (no fog contribution).
- The state of the sampled calls (HIRO stage, first frames of the battle): `LLM = [2867 2867 0; -2867 -2867 0; 0 -4096 0]`, `LCM = [2048 3856 4761; 2048 4608 0; 1536 6336 0]`, `BK = (2048, 2048, 2048)` (`0x80 << 4`), `FC = 0`, base colour `0x7f7f7f`. In RAM the `LLM` is the scene direction matrix at `0x800a767c` (`*0x800693c0`) and the `LCM` is the matrix 0x20 after it (`0x800a769c`); the same `LLM` words also sit at `+0x4c` of the dancers' nodes (stride 0x100). None of the documented initial light sets matches: the lights are animated (`light_anim_update`, `decomp/d_80029fb0.md`), so the GTE state is not a table constant.
- Engine: `model/light.[ch]` (the arithmetic; per-stage tables read by `extract/extract_lights.c` from the overlays' `scene_lights_set` arguments into the content scripts, HIRO's the overlay's own matrices copied over the EXE's defaults), `bust_actor_node_lights` (`app/scene.c`: `LLM = (L x R) >> 12` with `R` the node's composed pure rotation) and the shading in `emit_mesh` (the corner's normal record and base colour through `bust_light_ncd`, every dancer face; `BUST_UNLIT=1` turns it off). Validated numerically in `tests/test_light_oracle.c`: the arithmetic reproduces four `NCDS` outputs sampled from the real GTE exactly; FRIE's table (colour matrix, back colour) equals the RAM's dancer block and its direction matrix built from the eulers is within 1 of 4096; the node matrices from the engine's pose are within 476 of 4096 of the RAM's `node + 0x4c` (31..85 for most nodes, nodes 0, 13, 14 looser). Not modelled: the original's once-per-pose refresh (the engine lights per frame).

### Light inputs read from the battle RAM

From `proprietary/re/SCES01313_battle_ram.bin` (FRIE vs FRIE):

- The scene light state is FRIE's light set 0 from `decomp/overlay_stages.md`: colour matrices `0x800692f0 + 0x20*i` = `3200 -1344 0 3840 -1040 0 3632 -1024 0` (light 0) and `4000 -1680 2048 4000 -1296 2048 3920 -1280 2304` (lights 1, 2); back colours `0x80069370 + 4i` = `0x989090 0xb4b4b4 0xb4b4b4`. Light 1 is published to the P1 dancer block (`*0x800693e8 = 0x80134b54`, +0x4400 direction matrix, +0x4420 colour matrix, +0x4440 back colour), light 2 to P2 (`*0x800693f0 = 0x801aec84`).
- `*0x800693c0` (the "scene light matrix", `0x801b3084` in the capture) is the direction matrix: rows `[-2922 2106 1952] [2922 -2106 -1952] [1332 3822 630]`; row 1 = -row 0, as `light_anim_update`'s quirk (2) says.
- `node.light` (+0x4c) `= (L x R_unscaled) >> 12`, `L` = that direction matrix, `R_unscaled` = the node's composed rotation before `ScaleMatrix` (the node's +0x2c `world` is already scaled: ~130 for a unit axis on the dancers, so it must be un-scaled first). With `R` rebuilt by normalising each column of `world` to 4096, `L x R` matches the nodes' light matrices to within ~30/4096 (the error of the crude normalisation) for dancer nodes 0, 3, 9, while `L x R^T`, `R x L` and `R^T x L` are off by 1600+; node 3's light matrix is a different sign pattern from node 0's, as its rotation is. The product order is established; the exact rounding is not. The product is `gte_light_matrix_build` `0x8004abb0`.
- GTE constants set by the loader (`decomp/f_8003586c_loader.c`): far colour `(0,0,0)` (`SetFarColor`), `SetFogNearFar(0xc48, 0x1060, 0x60)`; the stage context's back colour is `0x80` and the dancers' `0xc0` before `light_anim_update` overwrites them (`SetBackColor` stores `c << 4`). The light pass is `NCDS` (diffuse groups, `RGBC` = the group's colour) and `MVMVA(LLM) + SQR^k + CDP` (specular groups, k = header >> 24).

### The light pass against the pool packets

The primitive pools (`node + 0xf8` / `0xfc`) keep each vertex's lit colour (POLY_GT3 `rgb0/1/2` at packet `+0x04/+0x10/+0x1c`, GT4 adds `+0x28`) between frames, so they are an oracle for the light pass (`engine/tests/test_char_pool.c` on the frozen FRIE battle RAM, player 2). With the matrices read from the RAM (`LLM = node + 0x4c`, `LCM = block + 0x4420`, `BK = block + 0x4440`; P1's block `0x80134b54`) and the corner's normal and base colour from the global shade table entry `glob[col[k]]`:

`ir_i = clamp((LLM row i . n) >> 12, 0, 0x7fff)`, `c_j = clamp(((BK_j << 4 << 12) + LCM row j . ir) >> 12, 0, 0x7fff)`, `rgb_j = clamp((base_j * c_j) >> 12, 0, 255)` (no fog term)

reproduces the packet colour exactly (0..2 of 255). Packet values reach 243 (the texture is modulated by `rgb / 128`, so lit colours brighten up to ~1.9x); with `base = 0x7f` and `BK = 180` the ambient part is `0x7f * (180 * 16 / 4096 = 0.70)`.

Packet i pairs with face i of the slot (`Layout.faces`, quad attributes reversed as in `tools/mesh/extract_char_mesh.py`); each node's pool run holds exactly one packet per face of the node, the runs contiguous (node n's ends where node n + 1's begins), and a face culled this frame keeps an older frame's packet.

Seam corners: the light pass lights each node's normal records with that node's own light matrix (`node + 0x4c`), and a face of another node that indexes those records (the global `col` index lands in a neighbour's records) takes the neighbour's lit colour. Relit with the record's owner node's matrix, every such corner reproduces its packet (node 3's corners on records 63..65 by node 0's matrix, node 9's on 101..109 by node 1's, on 333..340 by nodes 7 / 8's). Engine: `bust_shade_entry.node` (the owner, set in `build_shade_table`), used by `emit_face`.

Measured: 90 % / 92 % of the drawn corners within 8 on the two pool buffers; the rest are nodes 13 / 14 (the engine's own pose gives them light matrices ~10 % off; with the RAM's matrices their records match exactly) and the head's coincident untextured faces paired with each other.

### Shiny normal records

The light pass has two runs (disassembly of `0x8002e618`, and the real game's pool packets). A type-1 node's normal records are `+0x7c` plain ones then `+0x80` shiny ones. The plain run is NCDT / NCDS with the record's RGBC word. The shiny run loads the record's colour word's low 24 bits as RGBC and, per normal, runs `MVMVA` (`0x4a4a6412`: sf 1, the light matrix, V0, no translation, lm 1), then `SQR` (`0x4aa80428`, sf 1, lm 1) as many times as the colour word's top byte, then `CDP` (`0x4b280414`): the light term is raised to the power 2^n, a narrowing highlight. KAPO's 27 records are all shiny (n = 3, normals of length 7372 = 1.8, base 0x333333: the chrome), ROBO has 22. Checked on a KAPO battle RAM (stage 10, frame 1300): 380 of 460 fresh G3 / G4 corners of the partner are reproduced within 2 (the rest drift with the animated lights). Engine: `model.c` keeps `sqr` per shade entry, `bust_light_ncd_sqr`.

### The stage light pass and the depth fog

Stage faces are lit. The frame function's light pass (`0x8002e618`, called per node before the packers) runs NCDT / NCDS over the node's normal records with the current light context, for the stage nodes as for the dancers: light 0 (stage ctx `+0x40` colour matrix, `+0x60` back colour; light matrix = the stage direction x the node's rotation, `node + 0x4c`). HIRO's light 0 (its setup never calls `scene_lights_set`): colour matrix (2048, 3856, 4761; 2048, 4608, 0; 1536, 6336, 0), back colour 0x80 x 3, direction [2867 2867 0; -2867 -2867 0; 0 -4096 0]. All 400 on-screen stage corners of a HEAT-vs-HIRO frame (vsync 1000) that pair unambiguously match the real colours within 4 (`scene.c` stage branch; `extract/extract_lights.c`).

The "draw distance" is the depth cue. NCDT / NCDS are the depth-cued forms, and the light pass never sets IR0: it uses the IR0 the node's vertex transform (`0x8002e54c`, RTPT) left, i.e. the depth cue of the node's last own vertex, for the whole node. With FC = 0 the node fades to black: colour = lit x (1 - IR0 / 4096), IR0 = clamp((DQB + DQA x div) >> 12, 0, 0x1000), div = the GTE divide H / SZ. Fitted to the per-node fades in three HIRO dumps (1.0 at depth <= 12288, 0.762 at 13053, 0.456 at 14204, 0.29 at 14923, 0.159 at 15535, 0 at 16387): DQA = -0x8000, DQB = 0x4000000 (fully visible up to depth 12288, black from 16384): `stage_fx_reset` (`0x80039fd8`) calls `SetFogNearFar(0xc48, 0x1060, 0x60)` for every stage, whose DQA clamps to -0x8000 (`0x8004a500..0x8004a520`) and whose DQB is `(b << 12) / (b - a) << 12`. This is why the wall panels beside HIRO's screen are black in the real game. The engine applies it to every lit mesh face (`scene.c` `node_fog`), behind the graphics setting DEPTH FOG (ORIGINAL in the original preset, OFF in the enhanced one). Unlit faces (the literal-colour FT slots) are not faded.

### The lights animate per stage

The dancers' light blocks (and the stage's light 0) change every 45..75 frames (`tools/trace/light_trace.lua`, 101 samples over 1500 battle frames of HIRO): on HIRO the colour matrix's third column toggles between two states, `[7936 0 0]` and `[0 512 7936]` (a red-weighted and a blue-weighted flash, rows 0..2 of column 2), with the first two columns fixed at `4096 -2048` and the back colour at 192; both dancers' blocks change together and the direction matrix does not move. This is the stage's own light show, set by the stage overlay's per-frame code, not by a lerp: the values jump.

### Who animates the lights

`light_anim_update` and `scene_lights_set` (EXE `0x8002a388..0x8002aea4`) are the only EXE code that stores into the light target / interval arrays `0x80069208..0x80069380`. Every stage overlay except HIRO's runs its own light code in its per-frame function and then calls `light_anim_update` (`jal 0x8002a388`) once a frame; HIRO's lights change only through its own writes. Which overlays retarget the arrays (sites, triggers, sources), which write the dancer block's colour matrix directly (HIRO, GAS, PINK, ROBO), and the stage-specific writers (HIRO's floor-tile colour, KERY's spin, HEAT's flicker, GAS's spotlight, ROBO's flash) are in `decomp/overlay_stages.md` "Light writers per stage". Inferred: the roles of the writers (the addresses are read from the code).

Engine: `bust_light_anim` (`model/light.[ch]`: `light_anim_update` with the euler-fraction quirk, the retargets, KERY's spin and HEAT's flicker; the retarget tables are extracted from the overlays by `extract/extract_lights.c` into the content scripts' `light_retargets`), run once per game frame with frame_dt 2 from `main.c`; `tests/test_light_anim.c`. Light 0 (the stage context's) takes every retarget (each site's loop runs over lights 0..2, index 0 first); the shadow follows each dancer's own animated light; the light directions use the integer RotMatrix (`decomp/Functions.md` `0x8001dfac`). The direct block writes (FRIE's third trigger, HIRO, GAS, PINK, ROBO) are ported as stage scripts.

Checked against the real game: `engine/tests/test_light_replay.c` replays per-frame captures (`tools/trace/battle_dump.lua`, player 1's score held to cross tiers 1 and 2 and back) of FRIE, STRI, KERY, HEAT, SYOW, PINK, KITY and KAPO: loading a frame's light arrays (`0x800691c0..0x80069390`) and stepping one frame reproduces both dancers' blocks (`+0x4400`) and light 0's (stage context `+0x20`) in all 1785 changed frames (PINK with its column-1 write applied where the RAM shows it). HIRO, GAS and ROBO write the blocks directly and have their own replays (`test_hiro_replay.c`, `test_gas_replay.c`, `test_robo_replay.c`).

## The planar shadow (`shadow_draw`)

- Caller: `shadow_draw` (`0x8002e338`, `decomp/d_80029fb0_render.c`) runs per dancer from `render_driver` (`0x80031138`, call at `0x800315d0`) unless the stage type is 1 (STRI) or 11 (ROBO, where only the special dancer casts one) or the camera's eye is at or below the floor (eye y `0x80061474` <= 0: `lw` at `0x800315b4`, `blez` at `0x800315bc`). It projects along row 0 of `*0x800693c0`, which `render_driver` sets to that dancer's own light block `+0x4400` (the frozen RAM: `0x801b3084` = FRIE's `0x801aec84 + 0x4400`), so each dancer's shadow follows its own animated light; no shadow while that row's y <= 0.
- Pieces: the type-4 nodes of the dancer's mesh (FRIE: nodes 26..41, the "blocky humanoid" of `formats/Animations.md`) are shadow pieces. The n-th piece (stream order) follows the node `list[n]` of the byte list at `CharStruct + 0x36d2`; FRIE's list, read from the frozen RAM: `0, 1, 2, 3, 4, 6, 8, 18, 15, 11, 13, 14, 16, 17, 19, 20`. The list is built at load time and stored nowhere on the disc or in the EXE: the dancer overlay's init (`0x80057f1c[id]`) writes it, the post-build hook (`0x80057f8c[id]`) can rewrite entries (SYOW's through its `0x10000` command, `formats/Animations.md` "SYOW's alternate body chain"), and the hand commands of the `char_event_a` hook rewrite entries too. All 14 dancers' lists were read from the real game (`tools/trace/dancer_probe.lua`); run in the interpreter, init plus post-build gives the live list for 13 dancers, and HIRO's live list is that list after one hand command (piece 13 to node 24). The content scripts' `shadow_nodes` and `shadow_writes` hold them (`engine/src/model/shadow_nodes.c`, `engine/tests/test_shadow_nodes.c`). Piece counts: HEAT 14, STRI 15, FRIE 16, HAM 14, KERY 14, SYOW 14, PINK 14, KITY 17, HIRO 14, GAS 14, KAPO 14, ROBO 14, PET 8, SHOP 6.
- Piece layout (`tools/mesh/extract_char_props.py`): `+0x10 u32 nv`, `+0x14 u16 ntri`, `+0x16 u16 nquad`, vertices at `+0x4c` (SVECTOR, 8 bytes), then 8-byte records `{u8 idx[4]; rgb; code}`, triangles first. A triangle's corners are the record's bytes 1, 2, 3 (byte 0 is not a corner); a quad's F4 takes bytes 3, 0, 2, 1 in the GPU's vertex order; both face-test bytes 1, 2, 3 (decomp `shadow_node_draw` `0x8002dfd8`).
- Projection: each vertex goes through the body node's world matrix, then is flattened onto the floor plane `y = 0` along the light direction `p = *0x800693c0` (s16 x, y, z; `p.y > 0` required): `x' = x - p.x / p.y * y`, `z' = z - p.z / p.y * y`, `y' = 0` (`m[0][1] = -p.x * 0x1000 / p.y`, `m[2][1] = -p.z * 0x1000 / p.y`), then projected like any mesh vertex.
- Draw: only front-facing polygons (`(b.y - a.y) * (c.x - a.x) < (b.x - a.x) * (c.y - a.y)`), as flat `0x30` grey, semi-transparent mode 2 (subtractive), in the far OT bin (`0x3f9c`) after the floor and before everything else, with the mask bit set so overlapping pieces darken once.
- The light direction is row 0 of `RotMatrix(euler of light 0, entry 0)` of the stage's `scene_lights_set` arguments: FRIE `(0, 1664, 3744)` gives `(-2921, 2105, 1951)` against the RAM's `(-2922, 2106, 1952)` (the light animation moves it by one unit). HIRO (no `scene_lights_set`): its light matrix is the overlay's own, copied whole (`0x801e465c`, row 0 `(2867, 2867, 0)`; `decomp/overlay_stages.md` "Exceptions and notes").
- Engine: `emit_shadows` in `app/scene.c`; the mask bit is `bust_poly.mask` (`tests/test_gfx.c` `test_mask`). Against the frozen FRIE frame (`tests/test_char_packets.c`): 176 of 184 engine shadow polygons have a real counterpart and 180 of 183 real ones an engine polygon; the engine's sit on the real ones within 6 px for 74% and within 24 px for all, with the same centroids to 3 px (the shadow stretches the pose residual). With a 31 degree light and a horizontal camera the shadow is a long thin streak beside and behind the dancer.

## Mesh faces against the real packets

### Stage quads: the corner order

A stage quad record's `idx u8[4]` is in ring order and its uv / colour arrays are stored reversed relative to it (corner k takes array entry 3 - k), the same as the characters; triangles (0x94) need no permutation. Matching the engine's polygons to the real stage packets by screen position (`tools/stage/match_stage_packets.py`) pairs every corner with the reversed arrays: HIRO frame-1000 dump 50 / 50 GT4, FRIE battle RAM 189 / 189 GT4. At vsync 1000 every one of the 49 on-screen stage packets matches the engine (corners, uvs, colours); the engine draws no on-screen stage polygon the real frame lacks except 14 edge-on slivers 1..2 px tall (node 22's step tops at the camera's height). Unmatched: the animated stage nodes (FRIE's flying prop).

A node's prim pool keeps the last values of faces culled since and of whole nodes the overlay stops transforming (in the HEAT-vs-HIRO dumps nodes 2..5, 9, 11..18, 23, 25, 27, 28 keep the same view-space matrix when the camera moves between vsync 1000 and 1300), so only packets linked into the frame's ordering table count (`OT=8006b528 tools/stage/match_stage_packets.py ...`).

### Type-2 nodes are instances

A walker node of type 2 has an 8-byte state `{u32 2, u32 k}`; it draws the geometry of node `self + k` (a type-1 node) under its own matrix. In the RAM its `+0xdc` geometry pointer is that node's struct (STRI: nodes 0..2 point at node 3's `0x800a10e4 + 3 * 0x100`, 4..6 at node 7). Only STRI's stage uses them: 44 nodes in groups of four, `4j..4j+2` type 2 with k = 3, 2, 1 and `4j+3` type 1 (the jail-bar walls each side of the stage and their repeats; nodes 40..43 are plain type 1). The real game's STRI frame (battle frame 620, eye (0, 752, 4000)) links the instances' gouraud-textured quads (texture pages 8 / 9, far OT bins); the engine matches every far-bin packet (`model.c` `bust_mesh_faces`; `tests/test_ref_mesh.c` counts the 552 instance faces apart, the Python reference does not draw them).

### A dancer's own texture pages

A dancer face's flag names its material in b0's low five bits: an index into the dancer's own TIM table (`prim_template_build` `0x80028148`: `mats + (flag & 0x1f) * 0x30`, the record's uv origin added to the template's uv, its CLUT plus the row `b1 * 0x40`, its texture page). The table is the dancer's own picture table (`0x80057eac[player][id]`, the texture file's entries after the overlay), loaded for player 1 at the places `0x8005937c[k]` = `{clut x, clut y, image x, image y}`: `(960, 0, 704, 256)`, `(976, 0, 768, 256)`, `(992, 0, 832, 384)`. Material 0 is the body atlas, 1 the TIM after it, 2 the third; the template's uv are TIM-local and the CLUT row is one of that TIM's own.

- Material 1: PINK (9 faces, its eyes: flag `0x21`) and STRI (16 faces, flags `0x0801` / `0x0901`), both costumes. In PINK's battle RAM (player 2), its head node 12 has 240 textured packets on texture page `0x1f` (the atlas, CLUT x 960) and 9 on page `0x1e` (CLUT x 976, row 16); the mesh's node 12 has exactly 9 composite faces with flag `0x21` (the rest `0x20`). PINK's blink group 0 (commands `0x65..0x67`) writes into that TIM.
- Material 2: HIRO's costume B alone (162 faces, rows 0 and 1). Its third TIM is 256 x 128 with two CLUT rows (costume A's is the 72 x 96 blink sheet, which no face names); the faces' uv reach (215, 121). No capture of that costume exists: read from the packer and the files.
- Every other face of every dancer, costume and side is material 0.

Engine: `bust_mesh_face.tim` is the material, `bust_face_texmap.char_texture2` / `char_texture3` the textures (`bust_actor.texture2` / `texture3`; the third is loaded only when `bust_mesh_char_materials` finds faces of material 2). `tests/test_char_materials.c` checks every dancer file: each named material is a TIM of the texture file, the faces' texels lie inside it and their rows are its own.

### The dancers' slots against the real pools

A node's pool run holds one packet per primitive the node draws, so the engine's face count per node can be checked against every dancer's battle RAM (player 2; the counts read in packet order, a composite packet's primitives counted each).

- Slots `0xa4` / `0xa6` (gouraud textured, no second colour table: KAPO's eyes and chest, ROBO's eyes) are pairs: a G3 / G4 underlay lit from `col`, then an FT3 / FT4 decal at `0x808080` (flat, unlit; its transparent texels show the underlay). The same holds on stage meshes: SYOW's stage node 6 (16 `0xa4` + 1 `0xa6`, TIM 1 row 1) draws 17 eye faces, each a G3 / G4 on the same corners straight before its FT3 / FT4 at 128, and the engine's underlay colours equal the real G3s', e.g. (95, 120, 242) (read from a SYOW battle's GPU dump at battle frame 1000).
- Slots `0xa0` / `0xa2` (flat textured, literal rgb at +4, uv at +8, flag at +0xe / +0x10) are drawn on dancers too (ROBO's head: 42 + 9).

With both, every node of the 12 stage dancers equals the pool count (HEAT's mirror in costume B aside). `tools/ref/mesh_ref.py` restates both.

### Stage composite slots

Inferred from the real game's frames (`tools/trace/battle_dump.lua BD_VRAM` on KERY's stage, battle frames 700 and 1300; the stage draw routine is not disassembled for this): stage meshes' composite slots `0x9c` / `0x9e` are drawn as the characters' are: a gouraud underlay in the record's first colours (`col`, `+4`), then the textured decal modulated by `col2` (`+0xa` triangle / `+0xc` quad), whose transparent texels show the underlay. KERY has 170 such faces, HAM 38, SYOW 8, no other stage any.

A stage's pair has no depth bias, so its order is the submission's: `scene.c emit_mesh` walks the faces last first ("The OT bucket and its ties") but keeps each pair underlay then decal. Engine: `model.c bust_mesh_faces` emits the pair for stages (part 1 the underlay); `tools/ref/mesh_ref.py` writes it too and `tests/test_ref_mesh.c` matches.

## The dancers' placement and movement

The placement fields, the per-tick rebase and steering, the root crossfade, the stage-11 markers, the per-character scale and the checks against the real game are in `mechanics/Placement.md`.

## The battle RAM as an oracle

`proprietary/re/SCES01313_battle_ram.bin` is a 2 MB PS1 memory image: virtual address `0x80000000`–`0x801fffff` maps to file offset `vaddr & 0x1fffff`. It is the only record of the engine's own computed values, and it is a read-only validation source (never committed).

| Address | What | Value in the neutral capture |
|---|---|---|
| `0x80061410` | VIEW (libgte MATRIX) | R = `diag(6150, -4096, -4096)`, T = `(0, 752, 4000)` |
| `0x80061440` | camera matrix | R = `diag(4096, -4096, -4096)`, T = `(0, 752, 4000)` |
| `0x80061468` | the camera's euler triple (s16 ×3, 4096 = 1 turn), turned into the camera rotation by `0x8004bbb0` | `(0, 2048, 2048)` = (0°, 180°, 180°) → `diag(1, −1, −1)` |
| `0x80061470` | the camera's eye (s32 ×3) | `(0, 752, 4000)` |
| `0x800613f0` | the camera's target (s32 ×3) | `(0, 752, 0)` |
| `0x80061490` | the camera's roll (s32) | `0` |
| `0x800a5a94` | the stage's node array, 27 × 0x100 | node 0: `node+0x2c` R = `diag(1536)`, T = `(-2175, 4607, -2800)` |
| `0x80134b68` | player 1's WorkCel node array, 42 × 0x100 | `+0x40` = `(-855, 765, 295)`: `A_POS`, the live position = `A_XFORM_T` + root × scale / 256 (`mechanics/Placement.md`) |
| `0x801aec98` | player 2's WorkCel node array, 42 × 0x100 | `+0x40` = `(713, 765, 295)`: `A_POS` (`A_XFORM_T` (708, 0, 236)) |

Node struct layout (0x100 bytes), from the workcel and stage arrays:

| Offset | Contents |
|---|---|
| `+0x2c` | the view-less hierarchy accumulant: 9× s16 R, 2 B pad, 3× s32 T |
| `+0x4c` | the light matrix (9× s16 R) |
| `+0x6c` | the GTE-load matrix `VIEW × node+0x2c`: 9× s16 R, 2 B pad, 3× s32 T at `+0x80` |
| `+0xdc` | the geometry struct pointer |
| `+0xf0` | the node type (1 = drawn geometry; 2 = an instance, "Type-2 nodes are instances") |
| `+0xf8` / `+0xfc` | the two double-buffered prim-pool pointers |
| `+0x40` | `+0x2c`'s translation (s32 ×3); on a WorkCel's root node, the placement |

The capture's state: clip 60 (the WAIT idle) at keyframe 13, both players. The RAM's per-node matrices are therefore the engine's own output for a known clip and keyframe, and the decoded pose reproduces them to within 3 units of translation and 3/4096 of rotation.

The per-node prim pools (`node+0xf8` / `+0xfc`) hold the double-buffered prim packets, one per primitive the node draws: the xy words are the screen coordinates the packet was projected to and the rgb words its lit colours, so a pool is an oracle for both (`engine/tests/test_char_pool.c`, `test_char_packets.c`, `tools/stage/match_stage_packets.py`). Only packets linked into the frame's ordering table were drawn this frame: a face culled since, and every node the overlay stopped transforming, keeps the values of an older frame.

## Verification

- The projection against the emulator's GTE: `tools/stage/emu_floor.py` patched to log `(IR0, IR1, SZ3, sx, sy, div, v, R, TR)` per `RTPS`. 732/732 samples agree with the formula above.
- The camera against the same emulator's floor pass: the floor's far edge (world `(-6656, 0, -6656)`) lands on screen `(15, 146)`; 6/6 sample points agree.
- `tools/dev/verify_render_claims.py` re-reads every value asserted here from the EXE and the battle RAM.
