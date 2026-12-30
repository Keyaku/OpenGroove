# Character and stage meshes

The in-RAM mesh structures and their on-disc source (`P_<code>A2.DFS` entry 0 for dancers, the `ST_<CODE>.DFS` mesh entry for stages): the per-node blocks, the walker's command stream, the type-4 prop nodes, the shade table, the primitive records, the vertex pool and the pose pass. The function and static-data index is `decomp/Functions.md`; the clip (animation) format is `formats/Animations.md`; the draw path is `Rendering.md`. Addresses are EXE virtual addresses; FRIE is the reference character.

## charStruct (`cs`) layout

| Offset | Field |
|---|---|
| `cs+0x08` | DFS entry 0, the mesh archive (word 0 = 42, the node count). Raw on-disc entry, live in RAM. |
| `cs+0x0c` | DFS entry 1, the delta-record cel/geometry archive (`blockSize=0x7a8`). The codec input. |
| `cs+0x14` | Node 0 (node *k* at `cs+0x14+k*0x100`); `cs+0x64..0x78` lies inside node 0. |
| `cs+0x3704..0x3710` | The dancer's clip tables: count and pointers (`formats/Animations.md` "Runtime layout: the per-player anim struct"). |

`draw_frame` (`0x8002d66c`) transforms a node's vertices into the scratchpad (`0x1f800000`, depths at `0x1f800200`) when vertex count + import count ≤ 0x80 (`0x8002d69c..0x8002d6d8`), else into its 0x840-byte stack frame.

## WorkCel struct (node stride 0x100)

The `workcel_build` (`0x80039b74`) context header, not a node (stage context `0x800a5a18`):

| Offset | Field | Source |
|---|---|---|
| `+0x00` | type (u8) | `sb s7` (`0x80039c70`) |
| `+0x01` | root count (u8; 24 in the stage context): the loop over `+0xec` | `0x80039cb0..0x80039cc8` |
| `+0x04` | mesh entry ptr | `sw s6` (`0x80039c74`) |
| `+0x0c` | node array (stage `0x800a5a94`), passed to `0x800299ac` | bump ptr |
| `+0x10` | node array + n·0x100, n·0x20 bytes | bump ptr |
| `+0x14` | `+0x10` + n·0x20: the per-root MATRIX array (roots × 0x20) | `0x80039cdc..0x80039d04` |
| `+0x18` | roots × 0x10 | `0x80039cdc..0x80039d04` |
| `+0x1c` | the per-root scale array (roots × 0x10) | `0x80039cdc..0x80039d04` |
| `+0x64..+0x78` | the context's tables: count and pointer at `+0x64` / `+0x68`; for type 3 the clip count, clip pointers, frame counts and header pointers at `+0x6c..+0x78` | `0x80016edc`, `0x80039e9c..0x80039ef4` |

The node fields:

| Offset | Field | Source |
|---|---|---|
| `+0x00..+0x27` | the 0x28 TRS copy (below) | `0x80029b24` |
| `+0xdc` | render-cmd ptr | `0x80029a74` |
| `+0xe0` | parent node ptr | `0x800299ac` from dir rec[0] |
| `+0xe4` | next-sibling node ptr (walker recursion) | dir rec[1] |
| `+0xe8` | first-child node ptr (walker recursion) | dir rec[2] |
| `+0xec` | root-link ptr (loader top-level list; chains the 3 roots) | dir rec[3] |
| `+0xf0` | dispatch type | `0x80029a74` |

## The e0 command stream and the node blocks

The e0 is one walker command stream of N nodes end to end (no separate prop area). The type-1 body and second-root nodes (8..25 for FRIE) have their states at `block_header + 0x20`: the `00 10 00 00 ×3` bytes before it are the tail of the previous node's 0x28 stream matrix, and the +0x20 word is the walker's type code. Type-1 parsing is `walk_cmd_stream.Mesh` / `extract_char_mesh`; the walker's `node_layout_build` is under "Primitive records".

### Per-node 0x28 transform block

Copied by the walker into `node[0..0x28]` at `0x80029b24`; it sits right after each node's geometry block in the stream. Read by `tools/mesh/extract_char_mesh.py` (walker-based).

| Offset | Field | Notes |
|---|---|---|
| `+0x00` | SVECTOR rot (3×s16 euler + pad) | FRIE: Y-axis only, vy ∈ {0,±2048,±4096,±8192}; 4096 = 360°. The L/R mirror. |
| `+0x08` | VECTOR scale (3×s32 /4096 + pad) | 1.0 default; n35 = 4628, n36 = 3625. The pad at `+0x14` is 0 in every node of all 14 dancers and 12 stages. |
| `+0x18` | VECTOR trans (3×s32 + pad) | The component at `+0x20` is the bone X offset (sign-flips across mirror pairs). The pad at `+0x24` is 0 in every node. |

The block is built into a matrix via RotMatrix at render; it is not a raw 3×3 (the obvious layout gives a zero row). The world translation is the VECTOR trans `(x, y, z)` at `+0x18`; composing `RAM[parent] × local(this packing)` reproduces every child node's RAM world T to a mean error of 3.3 and a maximum of 10 units on positions of magnitude about 3800. This is the same packing the root top-`s5` uses (`decomp/Functions.md`): root and child conventions match.

`rot_matrix` (`0x8001dfac`) is the standard PsyQ libgte build. The sine LUT is at `0x80051cc8` (`sin = tbl[a & 0xfff]`, `cos = tbl[(a & 0xfff) + 0x400]`, 4096 per revolution). The composition is `M = Rz(vz) × Ry(vy) × Rx(vx)` (X applied first, then Y, then Z), identified from the store pattern `m[0][0] = cy·cz`, `m[2][0] = −sy` (no x term), `m[2][1] = cy·sx`, `m[2][2] = cy·cx`. It is ported to `extract_char_mesh.local_trs` (full 3-axis euler; scale folds as R×S = column scaling). Rest bones are Y-only for most dancers; KITY, PINK and ROBO carry 4 non-Y rest bones each, KERY 2.

Integer form (Ghidra of `0x8001dfac`, matched by the light replay `engine/tests/test_light_replay.c`): the products go through GPF / GPL with sf = 1, each `>> 12` (arithmetic) before the adds:

- `m00 = cy·cz>>12`
- `m01 = (sz·(−cx)>>12) + ((cz·sy>>12)·sx>>12)`
- `m02 = (sz·sx>>12) + ((cz·sy>>12)·cx>>12)`
- `m10 = cy·sz>>12`
- `m11 = (cz·cx>>12) + ((sy·sz>>12)·sx>>12)`
- `m12 = (cz·(−sx)>>12) + ((sy·sz>>12)·cx>>12)`
- `m20 = −sy`
- `m21 = cy·sx>>12`
- `m22 = cy·cx>>12`

The float product differs by 1 in about one element of three during the lights' euler blends (`engine/src/util/math.c` `bust_rot_matrix_gte`).

### Type-4 node geometry

Every type-4 node of all 14 dancers ends byte-exact on the walker's size formula `0x4c + (nv + ntri + nquad) << 3`.

```
+0x00  u32   type code (4)      +0x04..+0x0c  0
+0x10  u32   nv                 +0x14 u16 ntri   +0x16 u16 nquad
+0x1c  SVECTOR[6]               (Inferred: bounding hull / anchor points)
+0x4c  SVECTOR[nv]              vertices (node-local; pose via the standard TRS chain)
then   ntri × 8 B               {pad u8 (0); u8 idx[3]; u8 R,G,B; u8 0}
then   nquad × 8 B              {u8 idx[4]; u8 R,G,B; u8 0}
```

All records carry the neutral `7f 7f 7f 00`; the engine colours them at runtime. FRIE's root-26 rig (nodes 26–41) assembles into a blocky low-poly humanoid figure (checked by rendering), a proxy body double whose role (shadow caster or LOD) is inferred. Extractor: `tools/mesh/extract_char_props.py` (walker-based; one OBJ per type-4 node, placed with the body's disc-pose world matrices).

## Pose pass: the per-node world matrix

The composed world matrix is persisted per node in the WorkCel. The engine bakes a global model → world downscale of about 0.0488, so the R-row norm is about 200, not 4096. The render-time walker `render_walk` (`0x8002dc08`; recurses `+0xe4` / `+0xe8`, type `+0xf0`) loads each node's matrix into the GTE through three libgte helpers, pinned by the ctc2 control-register target:

| Fn | ctc2 regs | libgte | source arg | WorkCel field |
|---|---|---|---|---|
| `0x8004b150` | cr0..4 | SetRotMatrix | `node+0x6c` | world R 3×3 s16 at +0x6c (row-major) |
| `0x8004b180` | cr8..12 | SetLightMatrix | `node+0x4c` | light/normal MATRIX at +0x4c |
| `0x8004b1e0` | cr5..7 | SetTransMatrix | `node+0x6c+0x14` | world T 3×s32 at +0x80 |

`draw_frame` (`0x8002d66c`) then transforms the node's vertices with the matrices just loaded. World-up is Y (T index 1, `+0x84`): the joint Y span is much larger than X and Z. WorkCel array bases in RAM: P1 `0x80134b68`, P2 `0x801aec98`, STAGE `0x800a5a94` (27×0x100 structs whose `+0xdc` points into the loaded stage mesh entry at `0x8009ccb0`); node *k* = `base+k*0x100`. `tools/mesh/pose_from_ram.py` extracts them directly; the neutral-pose savestate gives an upright humanoid with height:width about 1.75:1.

### Producer: `pose_draw_walk`

`pose_draw_walk` (`0x8002dd20`; entry wrapper `pose_draw_walk_entry` `0x8002dfa0`) runs per node with `(a0 = node, a1 = s5 = parent world matrix, a2 = ctx)`:

- `rot_matrix` (`0x8001dfac`) builds the local matrix from the euler `+0x00` into the MATRIX pointed to by `node+0x28` (`0x8002dd78`), with T = `+0x18` / `+0x1c` / `+0x20` (`0x8002dd88..0x8002ddb0`). It is copied to `node+0x2c` (`0x8001e17c`, `0x8002de0c`) and its T multiplied by the parent's accumulated scale (`0x8002de14..0x8002de88`). The node's scale (`+0x08`) is not in the local matrix: it multiplies the parent's accumulated scale (`0x8002ddb4..0x8002de04`).
- Then `node+0x2c = s5 × local` via `0x8004acc0` (libgte CompMatrix, dest = m0×m1) plus the `0x8001e17c` copy.
- It builds the light matrix `node+0x4c` via `0x8004abb0`.
- It applies the node's scale to `node+0x2c` via `0x8001e1c4` (`0x8002deb0`).
- Then `node+0x6c = VIEW × node+0x2c` via `0x8004acc0` with the VIEW matrix at `0x80061410`.
- Recursion: the sibling (`0xe4`) keeps `s5` and the parent's scale; the child (`0xe8`) gets the composed matrix before the node's scale (on the stack, `sp+0x30`) plus the accumulated scale (`sp+0x20`; `0x8002df6c..0x8002df78`). So `node+0x2c` is the scaled, view-less hierarchy accumulant and `node+0x6c` adds VIEW.

VIEW at `0x80061410` is zero in the file image (inside the EXE's image, which ends at `0x80061800`), rewritten every frame by `camera_matrix_build` (`0x80016cf4`): the camera's look-at rotation, the eye negated into TR, and the X scale at 6150/4096 (the engine's normalised 1.5×, not an exact 1.5). In the neutral capture its rotation is the identity. The RAM layout is libgte `MATRIX`: 9× s16 rotation at +0x00, 2 bytes of pad, 3× s32 translation at +0x14 (`Rendering.md`).

Nodes 21–41 are three independent roots (`parent = -1`: node 0 body, node 21 second root, node 26 prop rig), chained only by `root_link` / `node+0xec`: 0 → 21 → 26. Each is its own producer call with its own top `s5`. In the neutral capture only root 0 was posed, so for nodes 21–41 `node+0x2c` / `0x6c` are zero (`formats/Animations.md` "The second root in a battle").

### Caller of `pose_draw_walk_entry`

The only `jal` site is `0x80037db0`, inside `stage_draw` (`0x80037af8`), a generic root-walker over the active render ctx `*(0x80097a2c)`. Per root (chain `node+0xec`, index = chain position): `a0 = root node`, `a1 = s5 = *(ctx+0x14) + root*0x20`, `a2 = *(ctx+0x1c) + root*0x10`. Mode dispatch on `*ctx`: `== 1` → `pose_draw_walk_entry`; otherwise `pose_children_local_lit` (`0x800169a8`) + `render_walk_entry` (`0x8002dce8`). Both branches compute `a0/a1/a2` identically.

- Each root's top `s5` is a flat per-object `MATRIX` array at `ctx+0x14` (stride 0x20: `s16 R[3][3]@0` + `s32 T[3]@0x14`), written at load by the seed loop of `workcel_build` (`decomp/Functions.md` "Top-`s5` seed"), with a parallel per-root scale array at `ctx+0x1c` (stride 0x10). It is not a head-bone bind.
- Sampled in the frozen battle: the active ctx `0x800a5a18` is the FRIE stage's StageCtx, `*ctx` = 2, 24 roots of 27 nodes. Roots 0 / 1 / 2 all have R = identity and T = (-2175, 4607, -2800) / (-2175, 4607, +2800) / (+2175, 4607, +2808); scale = uniform 0.375. The downscale rides the scale array and VIEW, not `s5` (`node+0x6c` R[0] = 2306 ≈ `VIEW.X 6150 × 0.375`).

## Primitive records

Byte-exact from the strides of `node_layout_build` (`0x800296f4`); the u16 flag at the record's end: b0 = the material in its low five bits (a dancer's own TIM, a stage's TIM list index; `Rendering.md` "A dancer's own texture pages") and the blend mode above them, b1 = the CLUT row.

A record's uv are its TIM's own, from the TIM's first texel. `prim_template_build` (`0x80028148`) adds the TIM's place in its texture page to them for the packets (the material's `+0x0e` / `+0x0f`), so a reader that holds each TIM as a texture of its own takes them as they are. One stage's mesh names a TIM off its page's origin: HAM's TIM 2 (120 x 40 texels at row 130), 224 faces with v 0 to 39 in the file and 130 to 169 in the packets of the real game's RAM (`engine/tests/test_stage_texels.c`, which also checks that every textured face of every stage lies on its TIM). An overlay's own packets (the floor, the sky) hold the page's texels.

| Slot | Stride | Prim | Layout |
|---|---|---|---|
| `0x94` | 20 | GT3 textured tri | `pad u8@0 (≡0) · idx u8[3]@1 · col u16[3]@4 · uv u8[6]@0xc · flag@0x12` |
| `0x96` | 24 | GT4 textured quad | `idx u8[4]@0 · col u16[4]@4 · uv u8[8]@0xc · flag@0x14` (= RAM quad) |
| `0x9c` | 24 | GT3 textured tri (2 shade tables) | `pad u8@0 (≡0) · idx u8[3]@1 · col u16[3]@4 · col2 u16[3]@0xa · uv u8[6]@0x10 · flag@0x16` |
| `0x9e` | 32 | GT4 textured quad (2 shade tables) | `idx u8[4]@0 · col u16[4]@4 · col2 u16[4]@0xc · uv u8[8]@0x14 · flag@0x1c` |
| `0x98` | 12 | G3 gouraud tri (untextured) | `pad u8@0 (≡0) · idx u8[3]@1 · col u16[3]@4 · flag@0xa` (no uv) |
| `0x9a` | 12 | G4 gouraud quad (untextured) | `idx u8[4]@0 · col u16[4]@4` (no uv) |
| `0x8c` | 8 | F3 flat tri, lit | `pad u8@0 · idx u8[3]@1 · col u16@4` (one shade index for the face) `· pad u16@6`; packer stride 0x14 = POLY_F3 |
| `0x8e` | 8 | F4 flat quad, lit | `idx u8[4]@0 (ring order) · col u16@4 · pad u16@6`; packer stride 0x18 = POLY_F4 |
| `0xac` | 8 | F3 flat tri, literal colour | `pad u8@0 · idx u8[3]@1 · r, g, b u8@4 · pad u8@7`: the packet colour is the record's rgb, unlit |
| `0xae` | 8 | F4 flat quad, literal colour | `idx u8[4]@0 (ring order) · r, g, b u8@4 · pad u8@7` |
| `0x90` | 16 | FT3 flat textured tri, lit | `pad u8@0 · idx u8[3]@1 · col u16@4 · pad u16@6 · uv u8[6]@8 · flag@0xe`; packer stride 0x20 = POLY_FT3 |
| `0x92` | 16 | FT4 flat textured quad, lit | `idx u8[4]@0 · col u16@4 · uv u8[8]@6 · flag@0xe`; packer stride 0x28 = POLY_FT4 |
| `0xb8` | 8 | F3 flat tri, literal colour, semi-transparent | `pad u8@0 · idx u8[3]@1 · r, g, b u8@4 · mode u8@7`; packer `0x8002ff4c`, stride 0x1c |
| `0xba` | 8 | F4 flat quad, literal colour, semi-transparent | `idx u8[4]@0 · r, g, b u8@4 · mode u8@7`; packer `0x80030000` (Ghidra): 0x20-byte packets, the POLY_F4 at +8 after two leading words, NCLIP-culled, corners `idx[3], idx[0], idx[2], idx[1]`, colour set at load |

The slots `0xa8`, `0xaa` and `0xb0`..`0xb6` are empty in every dancer and stage.

The flat slots were checked against the real pool packets of the HEAT-vs-HIRO vsync-1000 dump: HIRO's stage node 26 (4 × `0xac`, 44 × `0xae`, packets `0x20333333` / `0x28333333` / `0x283f3f3f` with the record's rgb) and HIRO's body node 15 (18 × `0x8e`, `0x28` packets whose colour changes per frame, i.e. lit). The F4 packet lists the corners `idx[3], idx[0], idx[2], idx[1]` (strip order of a ring). Users: HIRO's body 6 + 103 (most in the hidden second root), HEAT 52, KITY 30, ROBO 122, STRI 16, SYOW 6, HAM 12, GAS 12; stages HIRO 192, KAPO 36, KERY 44, KITY 170, ROBO 195, SYOW 54, HAM 2. `engine/src/model/model.c` and `tools/mesh/extract_char_mesh.flat_faces` (used by `extract_char_mesh`, `extract_char_anim`, `extract_stage_mesh` and `tools/ref/mesh_ref.py`) read them all; the glTF carries the literal colour as a flat material and drops the `0xb8` / `0xba` blend byte. The frame function `draw_frame` (`0x8002d66c`) calls the `0xba` packer `0x80030000` last.

- `0x90` / `0x92` (GAS stage 76, GAS 19, PET 4) are read from the records alone. Inferred: the quad's uv array reversed onto idx like `0x96`, the flag like the other textured slots; no capture of those dancers or that stage exists.
- `0xb8` / `0xba` (HAM stage 68, KERY stage 26) carry a mode byte, 1 in every record. The engine reads it like the stage flag's blend (m >= 1 = ABR m - 1, so the average). Inferred; no HAM or KERY capture exists.

### Tri versus quad index packing

All three tri slots (`0x94` / `0x9c` / `0x98`) reserve a 4-byte index field but use only 3, with a leading pad byte at +0 (always 0), so `idx` starts at +1. The three quad slots (`0x96` / `0x9e` / `0x9a`) fill all 4 index bytes, `idx@0`. Byte0 is 0 across all `0x94` / `0x9c` / `0x98` records (245 / 154 / 696) and varies on the quads. `0x9c` is a tri (3 corners) with two colour tables, not a quad. A tri read at +0 takes the pad as vertex 0 and loses the real third index, so the tri readers are `0x94` → `idx@1` and `0x9c` → 3 corners, `idx@1`, `uv@0x10`. `0x9e` has 4 corners and `0x98`'s `idx` is at `+1`.

`0x98` / `0x9a` are the bulk of the torso and skirt faces (nodes 11–25): flat per-vertex shade, no texture. Read this way FRIE has 882 vertices and 1435 faces (rest pose), with 0 records dropped on any slot.

### `node_layout_build`

The geometry branch (`0x80029724`, types 0/1/2) has all 24 strides matching (`0x8c..0xba`). Preamble: verts (`*0x74` << 3) → var-recs (`*0x7c` + `*0x80`, each `(*(p+4) << 3) + 8`) → `*0x84` << 2 → `*0x88` << 2 → typed slots. The slot counts are read with `lh` (signed). Type 3 → `0x8002995c`, type 4 → `0x8002996c`.

## Gouraud shade table: the `col u16` index

Every primitive record carries, parallel to its vertex-index field, a `u16[corners]` array at record+4 (`col`). It is not a colour: it is a global index into a normal/shade table. Each type-1 node's geometry block holds, right after its vertex array (and walked by the layout-builder's `+0x7c` / `+0x80` var-record loop), a run of variable-length records:

```
u32 colour@0 . u32 count@4 . SVECTOR normal[count]   (8-B entries: x,y,z,pad; most of magnitude 4096)
```

Concatenating every record's normals across all type-1 nodes in walk order yields a global table of exactly 1321 entries for FRIE, and `col` (maximum 1320) indexes straight into it. So `col` selects the per-vertex normal the engine feeds the GTE light pass and, via the colour header of whichever record that normal lives in, the surface's base RGB (libgpu packed: byte0 = R, byte1 = G, byte2 = B). FRIE's body uses 8 distinct colours, among them `0x446bba` (607 entries, the skin), the greys `0x7f7f7f` / `0xcccccc` / `0xb2b2b2` / `0x4c4c4c`, `0xa25e19` (151), `0x027f00` and `0x000099`. This is the static source for the gouraud-only slots `0x98` / `0x9a` (and a base modulation colour for the textured slots). `tools/mesh/extract_char_mesh.py --shade` emits these as `vn` normals plus `flat_<rgb>` MTL materials and per-vertex colours.

## Vertex pool: the seam tables

The two ×4-stride arrays between the var-records and the typed slots (counts `hdr+0x84` / `+0x88`) are the draw function's export / import gather tables (`draw_frame` loops over `s1+0xc` / `s1+0x10`). An export entry `{dst_global:16, src_local:8 (low byte)}` copies a node's transformed vertex into a context-global vertex array; an import entry `{dst_local:16, src_global:16}` pulls a vertex from that array into a local slot >= vert_cnt. A face index >= vert_cnt therefore resolves through the import table to whatever node exported that global slot (slots encode `node*0x100 + local`, except where an alternate chain node exports into the slots of the body node it stands for (SYOW 22, 25, 26 → 8, 9, 10); resolution runs in draw/walk order).

On FRIE every overflow index of all 26 type-1 nodes is covered (0 missing); node 12's head seam imports come from node 11 (its parent), not node 13; node 9 imports from both node 8 and node 1 (multi-source, impossible under any single-neighbour rule). `extract_char_mesh.py` (`Layout.exports/imports`, `pool_vert`) uses the tables; `--cull-seams` culls nothing for FRIE (node 12 seams are 54–61 units against a 42-unit internal median).

## Modeling convention

Hands are single low-poly mitten/fist blobs, with no per-finger geometry (PS1 polygon budget). A closed-fist hand cel is complete as it is; the same coarse simplification applies to the other extremities across the cast.
