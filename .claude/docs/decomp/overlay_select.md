# SELECT.DBI (index 2) and SELECT2P.DBI (index 3): dancer select and versus select

The two select-screen overlays. SELECT is the 1P dancer select (modes 11/12), SELECT2P the versus select (modes 15/16). Both install at `0x8009cca8`. SELECT: image to `0x800a5885`, BSS to `0x801ca871`. SELECT2P: image to `0x800a3485`, BSS to `0x801c84a8`. Reconstruction: `../../decomp/overlay_select_flow.c`; symbols `../../decomp/symbols/overlay_select.tsv` (`SELECT@` / `SELECT2P@` rows); rules in `../mechanics/FrontEnd.md`.

## SELECT (modes 11/12)

Init `0x8009ced4`:

- `clock_mode = 0`, text/gfx reset, load `(&PTR_s_DFS1_SELECT_E_BPE_800a55cc)[language]` (`dfs1\SELECT_{E,F,G,I,S}.BPE`, a BPE file) to `0x800a5888`, `bpe_decode` after it, sfx bank from entry 0 (bank id `0x801ca86a`), TIM tables `0x800a545c` (titlebar, noise) and `0x800a4eec` (the 14 `<Char>_sel.tim` plus the `<Char>m.tim` name tables, attached to the first table).
- Music: `xa_cue_channel(c)` + `xa_open(c, 0)` with `c = 0xc`, or `0x1f + 2*language` when `scene_kind == 1` (the "choose your dancer" voice).
- State: cursor `0x801ca808`; animation words `0x801ca80c..0x801ca844`; sub-state tables `0x800a55e0` (4 entries: `0x8009d4ac` intro, `0x8009e6bc` choosing, `0x8009eb08` confirmed, `0x8009ffa8` back), `0x800a55f0` (intro: `0x8009d4ec, 0x8009d7c0, 0x8009dcc4, 0x8009e4a0`), `0x800a5600` (choosing: `0x8009e738` confirm, `0x8009e858` sway, `0x8009ea9c` voice wait, `0x8009eb48`), `0x800a560c`; state `0x801ca828`, sub-state `0x801ca82a`; select phase `0x801ca86d` (0 choosing, 1 confirmed, 2 Start+Select, 3 idle voice ended); per-port repeat timers `0x801ca858/5a`, per-player view state bytes `0x801ca85c..0x801ca866` (initialised per port, `0x8009d174..0x8009d1d0`: placement `0x801ca85c` = 1, side mode `0x801ca85e` = 0, sequence `0x801ca860` = 2, direction `0x801ca862` = 0, `0x801ca864` = 0; and `0x801ca866[active_player] = 0`, `[other] = 1`).
- Masks: `0x801ca854` selectable, `0x801ca856` confirmable (see FrontEnd.md).

Rules (see FrontEnd.md): slot list `0x800a5628` (14 bytes); cursor `0x800a18e4` (wrap mod 14, skip locked slots > 9); confirm `0x8009e738` (sfx 0x100; Select held -> `alt_costume[active_player] = 1` at `0x80068754 + active_player`); `0x8009fe64` (substate after the confirm voice): `moveset_index[active_player] = (s8)slot_to_dancer[cursor]` (store to `0x80068770 + 4*active_player`, its first instruction), `sfx_banks_free_from(0x801ca86a)`, `gfx_state_init`, substate++. Exit `0x8009fed0`, back `0x8009ffa8` (Start+Select: next mode 9, else 5; overlay 5; the bank and gfx are released first).

The per-frame wrapper `0x8009d314` (`0x8009d38c..0x8009d3d4`) tests Start (edge) with Select held or pressed first and sets phase 2 and `xa_fade_out(0x50)` (the fade); the confirm `0x8009e738` then no longer runs (phase != 0), so only Cross with Select gives costume B.

### Textures and the label sheet

- `SELECT_E.BPE` (BPE-decoded DFS, 35 entries): 0 raw; 1 the panel (128 x 82 8bpp, as MODESEL entry 1); 2 and 3 188 x 128 4bpp; 4 the label sheet (256 x 128 4bpp, 6 palette rows: row 0 gold, 1 orange, 2 blue plates, 3 silver names, 4 gold); 5 (108 x 228) and 6 (216 x 228) 8bpp; 7..20 the 14 dancers' portraits (8bpp x 185 high, widths 92, 88, 112, 124, 104, 128, ...) in slot order (`0x800a5628` = `0,2,1,3,4,5,8,6,9,7,10..13`: entry 7 HEAT, 8 FRIE, 9 STRI, 10 HAM, 11 KERY, 12 SYOW, matched by rendering); 21..34 164 x 124 8bpp (name tables). Material table A (`0x800a4eec`, 29 entries) and B (`0x800a545c`, 6 entries: panel, ..., label sheet at B[3], entries 5 and 6 at B[4], B[5]).
- The label sheet's rectangles `(u, v, w x h)`: header "CHARACTER" `(0, 0, 190 x 18)` and "SELECT" `(0, 18, 122 x 18)` (placed at (98, 6) and (292, 6): centred on 256, so these are absolute); the ten names (9 high) HEAT `(0, 36, 66)`, FRIE `(68, 36, 78)`, STRI `(148, 36, 90)`, HAM `(0, 45, 76)`, KERY `(76, 45, 80)`, SYOW `(0, 54, 102)`, HIRO `(102, 54, 66)`, PINK `(168, 54, 82)`, GAS `(156, 45, 78)`, KITY `(0, 63, 100)` (by dancer code; the words are the dancers' names, `.claude/docs/engine/CONTENT.md` "Names"); the "1P2P" tags `(100, 63, 32 x 9)`; list cap `(0, 73, 140 x 24)`, plate `(0, 97, 140 x 18)`, 3-px edge `(0, 115, 140 x 3)`.
- The list shows ten rows (the four unlockable dancers are not in this list even with every unlock bit set); row r's name is at y 44 + 21 * r, plates from row 1 at y 59 + 21 * (r - 1), the cursor row's name uses palette row 0, the others row 3.
- The cursor frame (yellow 255, 255, 0), measured from the idle select's RAM: two boxes of `LineF3` pairs round the name, `(name x - 4, y - 3)..(name right + 3, y + 11)` and `(name x - 3, y - 2)..(name right + 2, y + 10)` (slot 0: `(218, 41)..(291, 55)`, `(219, 42)..(290, 54)`), and round each portrait column inside its verticals, yellow `(31, 59)..(161, 224)` and `(32, 60)..(160, 223)`, red `(349, 59)..(479, 224)` and `(350, 60)..(478, 223)`; the connectors, rail and stub are in "The layout".

### View origins

In the choosing state the view-origin array at `0x801ca818` reads (captured by `tools/trace/select_probe.lua`, booting the disc in pcsx-redux with `-cli -interpreter -bios SCPH7502.BIN` and tapping Start through the title and the main menu): entry 1 `(0x801ca81c, 0x801ca81e)` = (0, 33), entry 2 `(0x801ca820, 0x801ca822)` = (326, 33), entry 3 `(0x801ca824, 0x801ca826)` = (184, 33). The name list follows the centre origin (entry 3, x 184); the portrait, the 1P tag, the left noise panel and the frame lines follow entry 1 (x 0) (`tools/overlay/select_offsets.py` runs the draw functions on a RAM dump of the idle select; see "The layout").

## The intro

`tools/trace/select_intro_probe.lua` taps Start to mode 12, then logs the select's words at every vsync (and writes the RAM at the end). dt (`0x801ca82e`, from `0x80077540`) is 1: the select advances once per vsync (the PAL vblank). The init `0x8009ced4` copies the eight s16 at `0x800a55ac` to `0x801ca818`: `0x200, -8, 0, -184, 326, -184, 184, 256` = the header origin (x = the top noise band's width `0x801ca818`, y `0x801ca81a` = -8), list 0 (`0x801ca81c/1e`), list 1 (`0x801ca820/22`), the centre (`0x801ca824/26`). It also sets `0x801ca834` = 0x10 (shake amplitude), `0x801ca830` = `(rand() >> 13) * 0x400 + 0x200` (shake direction), `0x801ca86f` = 1.

Per frame, `0x8009d314`: `0x801ca86f ^= 1`, `0x801ca86e = 0x801ca86f + 1` (the noise TIM: B[1] noise0 / B[2] noise1, alternating), then the state's sub-state. The four intro sub-states (`0x800a55f0`), all sines from the EXE table `0x80051cc8` (5120 s16: one period of round(sin * 4096) plus a cosine quarter):

| sub | function | update | draws | frames (dt 1) |
|---|---|---|---|---|
| 0 | `0x8009d4ec` | `850 += 0x20 dt`, to 0x400 | one noise sprite (0, 0, 512 x 256), brightness `cos(838) * (sin(850) >> 5) >> 12` | 1..32 |
| 1 | `0x8009d7c0` | `82c += 0x30 dt` (to 0x400); `818 = (818 * 4096 - sin(82c) * 0x30 dt) >> 12` until <= 0 | header at x = 818; noise (0, 0, 818 x 33) and (0, 33, 512 x 223) | 33..50 |
| 2 | `0x8009dcc4` | `82c += 0x30 dt`; `k = sin(82c) * 0x30 dt`; `826 = (826 * 4096 - k) >> 12`, `822 = (81e * 4096 + k) >> 12`, `81e = 822`; ends when 822 > 32 (all three y = 33) | header, the body; noise in the gaps: (81c, 81e + 223, 185 x (33 - 81e)), (820, 822 + 223, 185 x (33 - 822)), (824, 33, 142 x (826 - 33)) | 51..62 |
| 3 | `0x8009e4a0` | `82c += 0x400 dt`; on wrap past 0xfff: new direction from rand, `834 -= 4`, at 0 the choosing state starts; shake `80c = (s8)((u32)(sin(830) * sin(82c) * 834) >> 24)`, `80e` the same with `cos(830)`; sway `832 += 0x200 dt` (wraps past 0x7ff), `840 = (u32)(sin(832) * 834) >> 11`, `842 = sin(832 + 0x800) * 834 >> 12`, `844 = sin(832) * 834 >> 12` | header, body | 63..77; state 1 from frame 78 |

The noise sprites: `SetSprt`, colour as above, u = `B[86e].u + rand() % 128 & ~1`, v = `B[86e].v + rand() % 128`, the clut and tpage of B[86e], wrapped in two `SetDrawMode` packets with texture windows `{0, 0, 128, 128}` and `{0, 0, 256, 256}` (off). Both noise TIMs are in the VRAM page at x 512 (noise0 at y 128, noise1 at y 0), so the window folds every sample into rows 0..127: both draw noise1's texels, with noise0's palette (row 236) or noise1's (row 235). All prims go to the ordering-table root `*0x8007753c` (LIFO): the noise, added last, is drawn first. `0x801ca838` is the exit fade (cos(838) brightness on every sprite; it ramps when the screen is left).

## The layout

`tools/overlay/select_offsets.py <ram.bin>` runs `0x800a003c` (header), `0x800a4450`, `0x800a36a0`, `0x800a1dd8`, `0x800a0864` on the dump `select_intro_probe.lua` writes, and once per seeded word, so each packet's dependencies are measured. Idle, slot 0, all origins as in "View origins":

| function | packets (creation order) | follows |
|---|---|---|
| `0x800a003c` | labels (98, 6) 190 x 18 uv (0, 0) and (292, 6) 122 x 18 uv (0, 18), sheet row 1; band (0, -8) and (128, -8) 128 x 41 (B[0] Titlebar rows 0..40 / 41..81), then two FT4 mirrored (256..384 rows 41..81, 384..512 rows 0..40) | (818, 81a), shake, sway 840 (x) |
| `0x800a4450` | an emblem (11, -142) 164 x 124 (entry 21: off screen at idle; the confirm animation `0x801ca84c` brings it down), a zero-height sprite and FT4 (entry 5), the right picture (326, 33) 185 x 223 uv (16, 0) (entry 6) | list 0 / list 1, shake, sway 842 (x and y); `84c` / `84e` curtains |
| `0x800a36a0` | player 1's portrait: FT4 mirrored (u w-1..0), x = 81c + 80c + 96 - w/2, y = 81e + 80e + 842 + 109 - h/2 (w, h from `0x800a5710`: the portrait TIMs' sizes, w in halfwords x 2), top rows clipped by `84c`; brightness 128 when bit `slot` of `0x801ca856` is set (0x3ff: the open dancers), else 32; the per-player placement function (`0x800a5758[85c]`) changes x / u / w during the slide ("The portrait's slide"). Player 2's portrait (a SPRT at 820 + 88 - w/2) is skipped while its curtain `0x801ca84e` (223 in the 1P select) covers it | list 0, shake, sway 842 (y) |
| `0x800a1dd8` | the 1P tag (126, 63) 32 x 9 uv (100, 63) row 4; the cursor's lines (yellow LineF2: brackets x name - 6 / - 5 and name + w + 4 / + 5, y name - 3 .. + 11; y name + 3 / + 4 from name - 3 to 184 and from 184 to 173; a rail x 173..176 to y 129; a stub 176 -> 160 at y 129 / 130); then per row: name, plate, edge: the cap (184, 33) 140 x 24 uv (0, 73) and edge (184, 57); rows 1..9 plate (184, 38 + 21 r) 140 x 18 uv (0, 97), edge (184, 56 + 21 r) 140 x 3 uv (0, 115); a last (184, 248) 140 x 9 uv (0, 115); names at (184 + dx, 44 + 21 r), cursor row palette 0, others 3 | the tag, the rail, the stub and the 184 -> 173 line follow list 0 and sway 842; the rest the centre and sway 844 (y); all the shake |
| `0x800a0864` | frame lines (y 59..224): yellow x 30 and 162 (list 0), red x 348, 480, 347, 481 (list 1); player 1's side mode `0x800a09f0 / 0d8c / 1150` (per `0x801ca860`): a noise sprite (0, 33) 185 x 223 (rand uv, B[86e], like the intro's) | list 0 / 1, shake, sway 842 (y) |

Draw order is the reverse (LIFO): `0864`, `1dd8`, `36a0`, `4450`, the header. The header is at y -8 and its labels at y 6 (origin `0x801ca81a` = -8); the list is the centre column, the portrait the left one; plates are at 38 + 21 r for rows 1..9 plus a 9-high strip at 248. The 2-px gap at x 324..325 between the columns is black; the clear colour that produces it is not known.

### The list past ten rows and the cursor

- The input `0x800a18e4` moves the cursor `0x801ca808` mod 14 (Up `(c + 13) % 14`, Down `(c + 1) % 14`; held: after 20 ticks, then every 10, `0x801ca858` / the fast flag); a cursor above 9 on a slot whose bit in `0x801ca854` is clear keeps stepping, so the unlocked slots 10..13 are reached. Sound 0x101 per move.
- The list draw `0x800a1dd8` draws rows 0..9 only (its loop ends at `local_40 < 10`; the last strip at y `0x801ca826 + 26 + 21 * 9`), and the cursor's bracket and connector only `if (0x801ca808 < 10)`. The name table `0x800a56c8` holds (w, h) per entry and `0x800a56e0` / `0x800a56f8` (picked by `0x80061498`) the uv: entries 0..9 are the ten names, 10 / 11 the 1P / 2P tags. `SELECT_E.BPE` entry 4 holds no other names.
- So an unlocked dancer (slots 10..13) is picked with its portrait shown but no row and no bracket in the list.

## The portrait's slide

Read from `0x800a36a0`, `0x800a3bd8..0x800a4138` and the tables, and measured on the real game with `tools/trace/select_intro_probe.lua` (`PROBE_TAPS="300:6,400:4,500:6,508:6,516:6"`, every frame's words and `select_frame.py` on dumps 300..330).

The portrait (`0x800a36a0`, sizes `0x800a5710[slot]` (half width, height)) is drawn for the shown slot `0x801ca86c`, not the cursor. Two machines per side p (p 0 the left portrait at `0x801ca81c`, p 1 the right at `0x801ca820`): a sequence `0x801ca860[p]` through `0x800a5748` = `{0x800a3bd8, 0x800a3c28 (nothing), 0x800a3c30, 0x800a3c28}` and a placement `0x801ca85c[p]` through `0x800a5758` (p 0) = `{0x800a3cac in, 0x800a3fb4 (rest), 0x800a3fbc out, -}` / `0x800a5764` (p 1) = `{0x800a3e34, -, 0x800a4138, -}`:

- idle (`3c30`): when `86c != cursor` it takes the move's direction `864[p] = 0x801ca862[p]` (the input `0x800a18e4` sets it 1 on Up, 0 on Down) and starts the slide out;
- out (`3fbc`): angle `0x801ca848` += `0x60 dt` to 0x400; down (0): `x = ((0xb9 + 81c) << 12 - cos(a) (0xb9 - x_rest)) >> 12`, the quad cut at the panel's edge 185 (width `0xb9 - x`, the mirrored picture's low u columns dropped); up (1): `x = ((81c - w) << 12 + cos(a) (x_rest - (81c - w))) >> 12`, to `-w`;
- at 0x400 the sequence returns to `3bd8`: the shown slot becomes the cursor of that moment and the direction is taken again, then in (`3cac`): down from `-w`, up from the edge 185, `sin(a)` from 0 to 0x1000, the same rounding (the whole `(A << 12 + s d) >> 12`).

Each half is 11 vsyncs at dt 1 (the trace: the angle 96, 192 .. 960 then 0x400). HEAT (w 46, rest x 50) down to FRIE (w 44, rest 52): x 52?, 55, 62, 72, 84, 99 (cut to 86), 115 (70), 133 (52), 152 (33), 171 (14), 185 (0); then FRIE -30, -17, -3, 9, 20, 30, 38, 44, 49, 51, 52. A cursor move during a slide is not queued: the burst Down at frames 500 / 508 / 516 slid HEAT out and FRIE's slot (1) was skipped, the in latching slot 2 (STRI) (the cursor at the turn). The name list's bracket and the emblem (`0x800a4450` reads the cursor) change at once; only the portrait slides.

The side-1 placements `0x800a3e34` / `0x800a4138` (the mirror image of the side-0 slide) enter from x 512 and are cut at `0x801ca820`; the 1P select does not use them (its second side shows the logo).

### The static behind a portrait

The static behind the portrait switches off like a TV on each change. `0x800a0864` calls, per frame, side p's mode `0x801ca85e[p]` (p = `0x80068782`, the active player) through `0x800a56b0` = `{0x800a09f0, 0x800a0d8c, 0x800a1150, 0x800a14d4}`, each with the angle `0x801ca850[p]` (side 0's is the intro's fade word, 0x400 when the body is up) and the frame's `dt` (`0x801ca82e`). The panel is the noise sprite at the list's origin `0x801ca818[p + 1]` plus the shake, 185 (`0xb9`) wide, rows `curtain .. 0xdf` (`0x801ca84c[p]`), u / v `rand() % 128` plus the TIM's base, palette `0x801ca86e`. `ex` below is `cos(0x801ca838)`, the screen's exit fade.

- 0 (`09f0`) shown / fading in: angle `+= 0x20 dt` to 0x400; shade `ex x (sin(a) >> 5) >> 12` (128 at rest). After drawing, if the placement `0x801ca85c[p]` is 2 (the portrait sliding out): shade `< 0x21` sets the angle 0 and mode 3, otherwise mode 1.
- 1 (`0d8c`) the picture collapses: angle `+= 0x60 dt`; at `>= 0x800` it draws at 0x800, stores 0x400 and goes to mode 2. Height `(sin(a) x 111 >> 11) + 1` (223 .. 1), top `(0xdf - h) >> 1`, cut below the curtain (`h -= curtain - top`, nothing when `h <= 0`); shade `ex x ((sin(a - 0x400) x 127 >> 12) + 0x80) >> 12` (128 .. 255).
- 2 (`1168`) the line shrinks: angle `+= 0x80 dt`; at `>= 0x800` it stores 0 and mode 3, then draws with the stored angle (the last tick one texel). One row at `+0x6f` (none when `0x6f - curtain <= 0`), width `(sin(a) x 23 >> 9) + 1` (185 .. 1) centred (`x + (0xb9 - w) >> 1`), shade `ex x 255 >> 12`.
- 3 (`14d4`) dark: draws nothing; when the placement is 1 (the portrait at rest) mode 0, which fades in from angle 0 (32 vsyncs).

At dt 1 the switch-off is 11 + 8 vsyncs, within the slide's 22, so the static is dark while the new dancer slides in and fades back after it rests. Engine: `bust_sel_side_step` / `bust_sel_side_rect` (`game/select_intro.c`), stepped after the slide; `tests/test_select_intro.c`.

## The choosing state and the confirm

The choosing dispatcher `0x8009e6bc`: while the phase `0x801ca86d` is 0 the input `0x800a18e4` runs; then the header `0x800a003c`, `0x800a4450`, the sub-state (`0x800a5600[0x801ca82a]`: `0x8009e738`, `0x8009e858`, `0x8009ea9c`, `0x8009eb48`), `0x800a36a0`, `0x800a1dd8`, `0x800a0864`.

- Input `0x800a18e4` (port `0x80068782`; pad words: edges `0x800687ea + 8 port`, held `0x800687e8 + 8 port`; Up `0x1000`, Down `0x4000`): an edge moves the cursor `0x801ca808` by -1 / +1 mod 14; holding repeats after `20 - 10 * 0x801ca868[port]` ticks of the timer `0x801ca858[port]` (+dt per tick), i.e. 20 ticks, then every 10 (`868` = 1 after the first repeat, 0 again on an edge). Slots 10..13 are skipped unless their bit is set in `0x801ca854` (Up steps down through them, Down up through them and wraps). An Up move sets `0x801ca862[port]` = 1, a Down move 0 (`0x800a1b30`, `0x800a1c40`, `0x800a1da8`), and each move plays sound `0x101` (`0x80035204(0x101, -1, -1, -1)`).
- Confirm `0x8009e738`: phase 0, an edge of `0x840` (Start / Cross), and bit `slot` of `0x801ca856` set: sound `0x100` (handle kept in `0x801ca836`), shake re-armed (`834` = 0x10, `830` from rand, `82c` = `832` = 0), the view mode `0x801ca866[port]` = 1, `0x80068754[port]` = 1 when Select (`0x100`) is held or pressed (costume B), phase = 1, next sub-state.
- Curtain (`0x800a4450`, every frame): `0x801ca84c += 0x801ca866 * dt * 8`, clamped to 223 (`84e` the same with `867` for the right side).
- Shake `0x8009e858`: waits until `84c[port] > 0xde`, then once plays sound `0x102` (flag `0x801ca86b`) and runs the intro's sub-state-3 shake (same arithmetic, same words) until the amplitude reaches 0, then the next sub-state.

Trace (`select_intro_probe.lua`, Start tapped at frame 120 after mode 12): frame 121 sub-state 1, `866` = 1; 122..149 `84c` = 8, 16, .., 216, 223; 149..163 the shake (amplitude 16, 12, 8, 4; the same per-frame values as the intro's); 164 sub-state 2 (`0x8009ea9c`, the voice wait) until 198; 199 state 2 (`0x8009eb08`, the confirmed state: sub-states 0..4 at frames 199, 215, 247, 269, 270; `826` = 256 from 215, `818` = -512 from 247, `850` = 0 from 269); mode 31 at frame 281.

The curtain's packets (`select_frame.py` on the dump at frame 135, `84c` = 120; slot 0): the emblem `(11, -22)` 164 x 124 (entry 21: x = 81c + 842 + 80c + 93 - 164 / 2, y = 81e + 842 + 80e + `0x800a5850[slot]` (48 for every slot) - 223 + 84c); the curtain, entry 5 (clut (640, 250)): `S (0, 33) uv (16, 223 - 84c) 92 x 84c` and its mirror `Q (92..184, 33..33 + 84c) u 107..16`; the portrait clipped to `(50, 153)..(142, 234)`, v from `84c - (y - 33)` = 103; the left noise `(0, 33 + 84c) 185 x (223 - 84c)`. The non-active side's curtain is entry 6 at `(820 + 842 + 80c, 822 + 842 + 80e)` `uv (16, (u8)(-33 - 84e)) 185 x 84e`: shut (223) in the 1P select, which is the right picture of the idle layout.

Inferred: the emblem is entry 21 + slot (only slot 0's was seen). The voice wait is the traced 50 ticks; it agrees with the sample: the select's bank (`SELECT_E.BPE` entry 0, SEDT) holds four cues, `0x101` (3080 frames), `0x100` (11648), `0x102` (12068) and `0x103` (18144, not used by SELECT.DBI), all at 12375 Hz, so `0x102` lasts 0.975 s = 48.8 ticks at 50 Hz and its slot is free on the 50th.

### Leaving without a choice

The 1P select has no back button: its input reads Up / Down and the confirm only (a Triangle tap does nothing). The per-frame wrapper `0x8009d314`, while the phase `0x801ca86d` < 2, has two exits: Start (edge `0x800`) with Select (`0x100`) held: phase 2, `0x801ca870` = 1, `xa_music_fade_start(0x50)`; and, at phase 0, the select's song ending (`0x80097abc == -1`): phase 3, `0x801ca870` = 1. With `870` set the wrapper runs the exit fade `0x801ca838 += 0x20 dt * 870` to 0x400 (every sprite's brightness is cos(838) >> 5: 32 ticks to black), then state 3 (`0x8009ffa8`) waits for the music to stop and leaves: mode 0x1f with `0x800693c8` = 9 (the main menu's init) after phase 2, 5 (the title's init) after phase 3 (disasm `0x8009ffcc..0x800a0010` and the mode graph in `.claude/docs/mechanics/FrontEnd.md`). SELECT2P is the same (`0x8009f7c4`: phase `0x800a3518 == 2` -> 9, else 5); its phase 2 comes from Start (edge) on either pad with that pad's Select (held or pressed) (`0x8009d310..0x8009d378`, pad words `0x800687e8 + 8 p`: `+2` the edge, `+0` held).

### The confirmed state: the exit

The voice wait `0x8009ea9c` ends when the voice slot of sound `0x102` (`0x80077598 + 8 * 0x801ca836`) is free: it calls `xa_music_fade_start(0x50)` (`0x8003cc0c`), sets `82c` = 0x400 and enters state 2 (`0x8009eb08`, sub-states `0x800a560c`). The side mode `0x800a0864` is not drawn in this state. Frames are from the trace above (`select_frame.py` on dumps at frames 205, 225, 246, 250, 252..268).

| sub | function | update (s = sin of the angle) | draws (creation order; drawn reversed) | frames |
|---|---|---|---|---|
| 0 | `0x8009eb48` | `82c += dt << 6`; at >= 0x800: angle 0x800, `82c` = 0x400, next; `81c = (185 s >> 12) - 185`, `820 = 512 - (185 s >> 12)`, `826 = 256 - (223 s >> 12)` | header, `4450`, `36a0`, `1dd8`; noise (81c + 185, 33, (185 - (185 s >> 12)) x 223), (325, 33, same width x 223), (185, 33, 140 x (826 - 33)) | 199..214 |
| 1 | `0x8009f2a4` | `82c += dt << 5`; at >= 0x800: `850` = 0x400, `82c` = 0, `85e[0]` = 0, next; `818 = (s >> 3) - 512` | header (x = 818); noise (512 + 818, 0, -818 x 33), (0, 33, 512 x 223) | 215..246 |
| 2 | `0x8009f7c0` -> `0x800a5620[85e]` | `0x8009f800`: `850 += 0x60 dt`; at >= 0x800: angle 0x800, `850` = 0x400, `85e`++; then `0x8009fb2c` the same | `f800`: one noise sprite (0, -8 + ((256 - h) >> 1), 512 x h), h = (255 s >> 12) + 1, colour `cos(838) * (0x80 + (sin(850 - 0x400) * 0x7f >> 12)) >> 12` (128 -> 255); `fb2c`: (( 512 - w) >> 1, 119, w x 1), w = (511 s >> 12) + 1, colour 255: a picture tube switching off | 247..257, 258..268 |
| 3 | `0x8009fe64` | `0x80068770[port] = 0x800a5628[cursor]` (the dancer), `0x80034e9c(0x801ca86a)`, `0x80034a18()`, next | nothing | 269 |
| 4 | `0x8009fed0` | waits for `0x80097abc == -1` (the music stopped), then the next mode by `0x800615b8` (scene kind) | nothing | 270..280; mode 31 at 281 |

Samples (frame: packet): 206 (from dump 205, `82c` 1472, s 3166): list 0 at x -43, list 1 at 370, `826` 84, gaps (142, 33, 43 x 223), (325, 33, 43 x 223), (185, 33, 140 x 51); 226: header at -73, gap (439, 0, 73 x 33); 251: (0, 39, 512 x 162) colour 226; 257: (0, 107, 512 x 25) colour 254; 258: (0, 119, 512 x 1) colour 255; 259..269: widths 506, 425, 263, 51, 1 at x (512 - w) / 2.

## SELECT2P (modes 15/16)

Init `0x8009ce2c`: loads `dfs1\st_sel.bpe` to `0x800a3528`; TIM tables `0x800a2e40` (`<Char>_k.tim`, titlebar, noise) and `0x800a2c00` (`<Char>_s.tim`), bank id `0x800a3512` (the sound bank's id only: `sb` of `sfx_bank_load_index`'s result at `0x8009ced0`, passed to the bank free `0x80034e9c` at `0x8009f744` / `0x8009f818`; the per-frame alternation is `0x800a3514` alone, `(+1) & 1` at `0x8009d2e4`–`0x8009d2f4`, the noise palette); `xa_cue_channel(0x1f + 2*language)`; initial cursors from `moveset_index[0..1]` and `stage_id` through `0x800a32a4`/`0x800a32b4`.

Tables (bytes read back): `0x800a32a4` id -> list position `0,2,1,3,4,5,7,9,6,8,10,11,12,13`; `0x800a32b4` list position -> grid cell `1,2,3,4,5,8,9,10,11,12,0,6,7,13`; `0x800a3304` grid cell -> dancer `10,0,2,1,3,4,11,12,5,8,6,9,7,13`; `0x800a3314` stage list position -> stage id `0,2,1,3,4,5,8,6,9,7,10,11`; `0x800a3450` 14 s32 by grid cell = `0 1 2 3 4 5 6 7 7 9 10 11 12 13` (the overlay's file ends inside the last word, the rest is zeroed BSS): the identity the costume rule compares; all distinct except cells 7 and 8 (dancers 12 and 5 by `0x800a3304`), so those two count as the same dancer.

State: per-player phase `0x800a3508` (s8 x2), per-player cell `0x800a350a` (u8 x2), stage position `0x800a3511`, cell mask `0x800a34ee`, stage mask `0x800a34f0`, state `0x800a350e`, sub-state `0x800a350f` (tables `0x800a32c4`: `0x8009d448 / 0x8009ddac / 0x8009e048 / 0x8009f768`; `0x800a32d4`: intro `0x8009d6e8, 0x8009d750, 0x8009d81c, 0x8009d978, 0x8009db90`; `0x800a32e8`: `0x8009e088, 0x8009e4c4, 0x8009e908, 0x8009ec64, 0x8009ef78, 0x8009f298, 0x8009f5c4`). Phase machine per port: `0x800a1ca8` (cursor, Up/Down/Left/Right with the 20/10 tick repeat) and `0x800a2258` (Start/Cross, Triangle). Per-port cursor steps: `0x800a2780` (-7), `0x800a27e8` (+7), `0x800a284c` (-1), `0x800a28e0` (+1), each refusing a locked destination. `0x800a1bd4` runs both ports and, when the phases sum to 4 (both 2), sets `0x800a3518 = 1` and advances the state. Exit `0x8009f5c4`: waits until the three sfx voices (`0x800a34d8/da/dc`) and `xa_channel` are done, then writes `moveset_index[0] = cell_to_dancer[cell0]`, `moveset_index[1] = cell_to_dancer[cell1]`, `stage_id = pos_to_stage[stage_pos]` and leaves by `scene_kind` (2 -> 17, 3 -> 21, 4 -> 23 {VIEW}, else 13; overlay 0 except 4). Back `0x8009f768`: next mode 9 (phase `0x800a3518 == 2`) or 5, overlay 5.

The costume rule (disasm `0x800a237c`–`0x800a2490`): at a lock (phase 0 -> 1 / 2) with Select held, `0x800a350c[p] = 1` and `0x80068754[p] = 1` (costume B); then, if the partner's phase is above 0 and `0x800a3450[cell[p]] == 0x800a3450[cell[other]]`, `0x80068754[p] = 0x80068754[other] ^ 1`, overriding Select; otherwise `0x80068754[p]` keeps its value. Engine: `game/frontend.c` (`v_costume`, `vs_same_dancer` with `select_order.bdat` `versus_same`), passed to `bust_battle_start_versus`; `tests/test_frontend.c`.

### The versus select's layout

Reached in pcsx-redux with `tools/trace/select2p_dump.lua` (pad 2 connected through `PCSX.settings.pads[2].Connected = true`; with one pad the menu hides the versus item and the cursor skips it) and its RAM dump (mode 16). Running the overlay's choosing-state function `0x8009ddac` on that RAM (so the animation words and material descriptors are the real ones) gives, in the 512-wide frame:

- the header band at y -8 (the panel `ST_SEL.BPE` entry 15, as in the main menu), the header label `(133, 6)` 245 x 18 `uv (0, 0)` of the label sheet (entry 16, palette row 1) and the player tags `(90, 39)` / `(194, 39)` 24 x 8 `uv (184, 112)` / `(208, 112)` (rows 8 / 9);
- 14 cells, 52 x 32 at `(26 + 68 * (c % 7), 49 + 42 * (c / 7))`, `c` row-major over the grid `10 0 2 1 3 4 11 / 12 5 8 6 9 7 13`: a flat black plate each and, for an open dancer, a portrait sprite from `ST_SEL.BPE` entries 1..14 (52 x 32 8bpp, one 256-colour palette each at `(640, 235 + k)`; matched by the sprites' palette rows): entries 1..5 for cells 1..5, 6..10 for cells 8..12; cells 0, 6, 7, 13 (the secret dancers) were locked in the capture; inferred: their entries 11..14 are assigned in cell order;
- per cell a frame of two bar pairs: x = cell x - 4, -3 and cell x + 54, +55, y 47..82, navy `(0, 0, 128)`, yellow `(255, 255, 0)` on player 1's cursor cell, red `(255, 0, 0)` on player 2's (here cells 1 and 2);
- the stage picture `(179, 135)` 154 x 64 (entries 23..33 of the same file, 11 of them; inferred: entry `23 + stage position`), ten name labels in two columns of five (left `(56, 139) (50, 152) (44, 165) (51, 178) (49, 191)`, right `(371, 139) (389, 152) (381, 165) (383, 178) (372, 191)`; sheet windows `(0,132,66) (68,132,78) (148,132,90) (0,141,76) (76,141,80) | (0,150,102) (102,150,66) (168,150,82) (156,141,78) (0,159,100)`), and two 18 x 13 tags at `(97, 230)` and `(323, 230)` (`uv (0, 168)` and `(24, 168)`).

The function ends with a full-screen 512 x 256 sprite (`uv (0, 128)`, clut `(576, 236)`) created last, so the LIFO table draws it first: the noise background.

### The versus select's frames over time

Measured with `tools/trace/select2p_probe.lua` (every frame 132..260 dumped), run through `tools/overlay/select_frame.py --ovl SELECT2P --entry 0x8009d298`.

Mode 15 (the init and the BPE load) lasts until frame 133 after the menu's confirm; the intro (state `0x800a350e` = 0, sub-states `0x800a32d4`) runs 133..206 (sub 0 ends at 133, sub 1 134..151, sub 2 152..182, sub 3 183..186, sub 4 187..206); the choosing state from 207. dt is the byte `0x800a3510`; `0x800a3514` alternates per frame (`(+1) & 1`, `0x8009d2e4..0x8009d2f4`) and `0x800a3513 = 0x800a3514 + 0x14` (`0x8009d300..0x8009d30c`); Inferred: `0x800a3513` is the noise TIM index, as `0x801ca86e` in SELECT.

The cursor frames pulse (`0x800a0674`, per port p): the counter `0x800a34f4[p]` += dt; from 8 the angle `0x800a34e0[p]` += 0x40 dt; at 0x800 both restart (a 39-tick cycle); colour = 255 - ((sin(angle) * 0x7f >> 12) * (`0x800a351e[p]` ^ 1)), player 1 (c, c, 0), player 2 (c, 0, 0). `0x800a351e[p]` is set by the Start handler `0x800a2258` (the port locked its dancer; sound `0x100`): a locked frame stays at 255. The formula gives the real packets' colours at frames 208, 212, 216, 220, 226, 232, 240, 256 (144, 129, 134, 157, 219, 255, 207, 138). The navy frames of the other cells are (0, 0, 128).

Intro words: `0x800a3488` header x, `348c` / `348e` the left name group's origin, `3490` / `3492` the stage group's, `3494` the right name group's x (its y is `348e`), `3498 + 4 c` / `349a + 4 c` cell c's x / y (y 49 top row, 91 bottom), `34d0` / `34d2` the shake, `34ea` the sway, `3504` the phase, `3519` the column pair in flight. The init (`0x8009ce2c`) copies the idle origins from `0x800a3290` (`0, -8, 22, 139, 179, 135, 355, 139`); the start values in the first dump are header 512, left group -136, stage y 293, right group 513, top cells -56, bottom cells 516, column 6, amplitude 18.

| sub | function | update | frames |
|---|---|---|---|
| 0 | `0x8009d6e8` | `3500 += 0x20 dt`; at 0x400 next; brightness `3502 = sin >> 5` (the noise) | 102..133 |
| 1 | `0x8009d750` | `3504 += 0x30 dt` (to 0x400); `3488 = (3488 * 4096 - sin(3504) * 0x30 dt) >> 12` until < 1 | 134..151 |
| 2 | `0x8009d81c` | `3504 += 0x100 dt` (to 0x400); v = (cos(3504) * -0x40 + 0x60000) * dt; cell k += v >> 12, cell 13 - k -= v >> 12; when cell k reaches 26 + 68 k both snap home, k--, `3504` = 0; after k = 1, next | 152..182 |
| 3 | `0x8009d978` | the same v moves cell 0 / 13, `348c` (+), `3492` (-), `3494` (-); when `348c` > 21 all snap home, next | 183..186 |
| 4 | `0x8009db90` | sound `0x103` once (flag `0x800a351b`); SELECT's shake with `3504` += 0x400 dt, amplitude `34e8` 18 - 4 dt a cycle, `34d0` / `34d2` = (s8)((u32)(sin / cos(34e6) * sin(3504) * amp) >> 24), sway `34ec` += 0x200 dt, `34ea = sin(34ec) * amp >> 12`; at amplitude 0 (reset to 18) the choosing state | 187..206 |

What follows which word (`select_offsets.py --2p` on the idle dump): the header `3488` and +2 sway in x; the P1 / P2 tags (`0x800a0178`) their cursor's cell (x - 4 / + 32, y - 10; +30 and -2 + p - 8 when both are on one cell; over the stage picture at (`3490` - 4 / + 134, `3492` - 10) for the port in `0x800a3515`); each cell its x / y and a sway multiplier c - 7 (top row) or c - 6 (bottom row) in x; the stage group (`0x800a0bd8`: the picture, blue bars at x - 4 / - 3 and + 156 / + 157, y - 2 .. + 65) `3490` / `3492` and the sway in y; the name groups (`0x800a0f60`: a black 152 x 83 panel at (x - 9, y - 5), blue bars at x - 12 / - 11 and + 145 / + 146, y - 6 .. + 79, five names on a 13-px pitch) `348c` / `3494` with -2 / +2 sway in x; the corner tags `3492` + 95 and the sway in y; everything the shake. Every cell has a black 52 x 32 backing (F4) under its portrait; the background is the full-screen noise (`ST_SEL.BPE` entries 21 / 22, as SELECT_E's 2 / 3), drawn under everything on every frame.

### Leaving without a choice (versus)

As in SELECT there is no back button (Triangle only steps a phase back): in the wrapper `0x8009d298`, while `0x800a3518` < 2, Start (`0x800`) with Select (`0x100`) on either pad sets `3518` = 2 and `xa_music_fade_start(0x50)` (to the main menu); with `3518` = 0 the song's end (`0x80097abc == -1`) sets `3518` = 3 (to the title); either sets `0x800a351a`, and the fade angle `0x800a3506 += 0x20 dt * 351a` dims everything (cos >> 5, the factor the tags' colour already reads) before state 3 (`0x8009f768`) leaves.

### The phases and the stage pick

`0x800a1bd4` runs each port's phase handler (`0x800a3444[phase]`), then each port's confirm / back `0x800a2258`, then: phases summing to 0 clear the picker `0x800a3515`, summing to 4 start the confirmed state. Per port p, phase `0x800a3508[p]`: a confirm (edge `0x840`) on an open cell (`0x800a34ee`) raises it: to 1 when the other port is still at 0, which makes p the stage picker (`3515` = p + 1), else straight to 2; at 1 a confirm on an open stage (`0x800a34f0`, position `0x800a3511`) makes it 2 (`3517` = 1). Each is sound `0x100` and sets the lock flag `0x800a351e[p]`. Triangle (`0x10`) lowers it: 1 -> 0 unlocks, and a partner at 2 becomes the picker at 1; 2 -> 1 for the picker (the stage is un-picked) or 2 -> 0 when the partner is the picker. Select (`0x100`) at the lock asks for costume B (`0x800a350c[p]`, `0x80068754[p]`); a second player on the same dancer gets the other costume. The first port to lock picks the stage, possibly while the other is still choosing. Trace (P1 Start at 260, P2 at 270, P1 at 300): P1 phase 1 at 261, P2 phase 2 at 271, P1 phase 2 and state 2 at 301.

### The versus confirmed state: the exit

Sub-states `0x800a32e8` (every frame 300..403 dumped):

| sub | function | update | frames |
|---|---|---|---|
| 0 | `0x8009e088` | the intro's shake again (sound `0x103` once; amplitude 18 - 4 a cycle); at amplitude 0 `xa_music_fade_start(0x50)` | 302..321 |
| 1 | `0x8009e4c4` | `3504 += 0x40 dt` (to 0x400); v = (cos(3504) * -0x40 + 0x58000) * dt; pair k (`3519`, from 0): cells k and k + 7 -= v >> 12, cells 6 - k and 13 - k += v >> 12; `348c` -= v, `3492` and `3494` += v until `348c` < -157 (then -168, 276, 526); when cell k < -55: cell k = -56, cell 6 - k = 516 (the bottom row is not snapped: it overshoots to -81, -80, -94, 546, 534, 537), k++, after k = 2 next | 322..339 |
| 2 | `0x8009e908` | the same speed for k = 3: cell 3 left, cell 10 right; at -55: -56 / 516 | 340..348 |
| 3 | `0x8009ec64` | the header out: `3504 += 0x30 dt`; `3488 = (3488 * 4096 - sin(3504) * 0x30 dt) >> 12` until <= -512 | 349..366 |
| 4 | `0x8009ef78` | `3500 += 0x60 dt` to 0x400: the noise (0, (256 - h) >> 1, 512 x h), h = (255 cos(3500) >> 12) + 1, colour 0x80 + (sin(3500) * 0x7f >> 12) | 367..377 |
| 5 | `0x8009f298` | the same angle: ((512 - w) >> 1, 127, w x 1), w = (512 cos >> 12) + 1, colour 255 | 378..388 |
| 6 | `0x8009f5c4` | the dancers committed; waits for the sound voices and the music | 389..402; mode 31 at 403 |

Drawn: sub-states 0..2 the whole screen (P1's tag over the stage picture while it is the picker: `(3490 - 4, 3492 - 10)`), 3 the header and the noise, 4 / 5 the tube alone, 6 nothing.

### The stage frame

Read from `0x800a0bd8`, and measured on the emulated frames of a trace with P1 the picker from frame 261 (`tools/trace/select2p_probe.lua`, `PROBE_P1=260`, `PROBE_P1B=300`). The stage picture is a sprite at `(3490 + 34d0, 3492 + 34d2 + 34ea)` shaded `cos(3506) >> 5`; its frame of two bar pairs (`0x800a182c`) is coloured by the picker `3515`: none -> `(0, 0, 0xff)`; a picker -> `v = 0xff - (sin(34e4) * 0x7f >> 12)` unless the stage is picked (`3517` = 1: `v = 0xff`), colour `(v, v, 0)` for player 1 and `(v, 0, 0)` for player 2; every channel then `x cos(3506) >> 12` (the leave fade). The pulse runs only while there is a picker, in this draw (after the frame's phases): `34f8 += dt`; past 7, `34e4 += 0x40 dt`; past 0x7ff both are 0. Trace (the frames following the odd dumps, red = green): 263..267 255, 269 231, 271 207, 273 185, 275 166, 277 150, 279 138, 281 131, 283 128, then back up to 231 at 297, 255 at 299 (the reset) and 301. After the pick (frame 301) only the partner's cursor changes.

### The versus select's button legend

Read from the disasm of `0x800a0f60` from `0x800a1508`; its sprites were run on both editions' idle dumps. The tail of `0x800a0f60` (the name groups) draws a two-button legend while the word `0x800a3506` is below 0x300 (`sltiu`, `0x800a1504`):

- The pulse: each piece's brightness is the sine table `0x80051cc8` at `(0x800a3506 + 0x400) & 0xfff`, `>> 5`: a cosine fading from full as the phase rises to 0x300.
- Left: an 18 x 13 icon (sheet uv 0, 0xa8 + the material's v; x = shake x + 0x61) and the text of `0x80055548[language]` (one string, "OK", for all five languages) at x + 0x76, through `0x8001ea68`.
- Right: the second icon (uv 24, 0xa8) at x 323 and the text of `0x80055598[language]` (one word per language, 6 to 9 letters).
- Positions: y = the group origin `0x800a3492` + `0x800a34d2` + 0x57 + the sway, + 8 for the icon: PAL 230, NTSC-U 214 (the idle dumps).
