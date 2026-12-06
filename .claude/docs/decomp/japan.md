# The Japanese first edition (`SLPS_012.32`) against PAL and NTSC-U

What differs between the Japanese disc and the PAL and NTSC-U ones: the disc, the EXE, the overlays, the rules, the front-end screens and the music. Disc: `proprietary/Bust A Groove/Bust A Move - Dance & Rhythm Action (Japan)/` (its `.cue` names a `(v1.1).bin` that is not there; give `tools/formats/disc_image.py` the `.bin` itself), unpacked into `proprietary/disc/ja/`. This is the game's first release, not a regional port of the PAL / NTSC-U code: its EXE is a separate, earlier build. The maps in `decomp/map_ja/` are made by `tools/editions/exe_map.py` (PAL -> JA; addresses and counts only).

## Summary

The game data is mostly shared with NTSC-U: the same 14 dancers and 12 stages, the same animations, the same move table, 21 of the 24 chart streams byte-identical. The code is not: about a sixth of the EXE's functions are identical or only relocated, and the front-end overlays share almost nothing with PAL. Timing and display are NTSC-U's (60 Hz, 240 lines, the 1.6 X stretch). The Japanese edition has other vocals or edits on seven songs, six dancers with different meshes, and its own art and front end. The sections below are byte compares, disassembly and the real game's GPU dumps unless marked inferred.

## The disc

- Boot file `SLPS_012.32` (`SYSTEM.CNF` `BOOT = cdrom:\SLPS_012.32;1`), text size `0x4d000` (PAL / NTSC-U `0x51800`), entry `0x80039b44` (PAL `0x8003cd64`).
- One language, so no per-language trees or names: `PLAYER1` / `PLAYER3` / `STAGE` (PAL / NTSC-U `PLAYER1E` / `PLAYER3E` / `STAGEE`), `DFS1\G_COMMON.DFS`, `JOCYUSEP.DFS`, `PRACTICE.DFS`, `SELECT.BPE` (PAL `G_COMM_E`, `JOCYUS_E`, `PRACTI_E`, `SELECT_E.BPE`); 12 files in `DFS1` (PAL 28). A `DUMMY` padding file (PAL `DUMMY.BIN`). No `989STUDI.STR`; four `XA\DANCEXA?.XA` (NTSC-U five).
- Against NTSC-U, by DFS entry (entry bytes compared):
	- `PLAYER2` / `PLAYER4` (mesh e0, animation e1, sound bank): e1 and the bank identical for all 14; e0 (the mesh) different for FRIE, GAS, HAM, HIRO, STRI, SYOW (both costumes, PLAYER2 and PLAYER4; GAS's PLAYER4 copy is identical), identical for the other eight. `tools/mesh/extract_char_mesh.py` decodes all six JA meshes with the same node counts; faces per slot differ (FRIE most; HIRO and HAM +4 in slot 0x9c; GAS and SYOW same counts, different bytes).
	- `PLAYER1` / `PLAYER3` (slot overlays and textures): entry 3 (the slot overlay `DBI_`) differs in size, entries 1 / 2 (small TIMs, the name art) differ, 4 / 5 same size different pixels, the rest identical (read for FRIE).
	- `STAGE\ST_*.DFS`: entry 0 (the stage overlay `DBI_`) differs in size for all twelve; the other entries identical, except KERY's entry 6 (a TIM, 27 724 vs 28 696 bytes), HIRO's entry 4 and KAPO's entry 2 (same sizes) (entries read for FRIE and KERY, sizes for all twelve).
	- `BIN1\*.DBI`: all six differ. `DFS1`: every file differs (Japanese art, fonts). `STR`: same sizes except `SOTY_END.STR`, whose contents differ (not examined).
- XA music, by channel (sector user data, bytes 24..2348): `DANCEXA3` identical; in `DANCEXA1` all 8 channels differ, `DANCEXA2` 6 of 8, `DANCEXA4` 2 of 8 (channels 6 and 7, 676 sectors against NTSC-U's 2386). Same-length channels differ in 98 to 99 % of their sectors, so they are different recordings, not mastering noise (NTSC-U vs PAL differ in 25 sectors). "The music" below compares the takes.

## The EXE

`tools/editions/exe_map.py` PAL -> JA (`decomp/map_ja/functions.tsv`): 121 identical, 33 relocated, 316 changed (paired by order; by normalised-word similarity 129 of them are >= 80 % alike, 63 60-80 %, 124 below), 239 PAL-only, 204 JA-only. NTSC-U -> JA gives the same counts but 238 NTSC-U-only against 239 PAL-only, so JA is not closer to either edition.

Data (`decomp/map_ja/data.tsv`): long aligned runs, deltas from -15 276 to -19 164 (the long runs to -19 016); for example PAL `0x80051c50..0x80054764` -> JA `0x8004e09c` (-15 284), PAL `0x80055a98..0x80056e14` -> `0x80051770` (-17 192), PAL `0x80056e2c..0x80059140` -> `0x80052aec` (-17 216).

Selected JA addresses:

| what | JA | PAL | NTSC-U | basis |
|---|---|---|---|---|
| chart pointer table (24) | `0x8004d980` | `0x80051530` | `0x800513dc` | the only word pointing at the first stream |
| chart streams | `0x8004d730..` | `0x800512e0..` | `0x8005118c..` | bytes |
| move records | `0x8005242c` | `0x80056754` | `0x80056700` | inside an identical data run |
| `main_loop` | `0x8001b174` | `0x8001d964` | | inferred (paired by order) |
| `pad_matcher` | `0x80027578` | `0x8002a118` | | inferred (paired by order) |
| `camera_matrix_build` | `0x800142ac` | `0x80016cf4` | | inferred (paired by order; its `0x199a` confirms the role) |

## Timing and display: NTSC-U's

- Chart streams: 21 of 24 byte-identical to NTSC-U's (60 Hz ticks). The three others: stream 1 starts at tick 920 (NTSC-U 955; equal to NTSC-U's stream 13), stream 3 is `520, 6266` (NTSC-U `532, 6264`; equal to NTSC-U's stream 15), stream 7 is `1065, 7393` (NTSC-U `870, 7397`; close to stream 19's `1071, 7386`). Their move codes are unchanged. Inferred: the first set's songs 1, 3 and 7 use the takes or timings NTSC-U keeps for the second set.
- `camera_matrix_build` `0x800142ac` loads `0x199a` (the 1.6 X stretch); `display_init` `0x8001b70c` sets 512 x `0xf0` (240 lines); `mode7_run` `0x8001adfc` compares with `0x708` (1800, the demo's length) and `0x1e`; `camera_init` `0x80016fe8` uses `0x12c` (300, the stage intro path). All are NTSC-U's values (immediates).

## Overlays

`overlay_install` (`0x8001c024`, PAL `0x8001e768`) works as PAL's: it copies the `DBI_` payload (blob + 0xc, `copy` bytes) to the base and zeroes the `zero` bytes after it. The four callers load the base from a pointer table at `0x80010d24` (as PAL's from its table at `0x80012098`):

| overlay | caller | JA base | PAL | table word |
|---|---|---|---|---|
| mode (`BIN1\*.DBI`) | `0x8002e1b4` | `0x80098758` | `0x8009cca8` | `0x80010d24` |
| slot, first | `0x80036f00` | `0x801d5888` | `0x801da7f0` (header at `0x801da7e4`) | `0x80010d28` |
| slot, second | `0x800370a0` | `0x801d9340` | `0x801de00c` | `0x80010d2c` |
| stage | `0x8003722c` | `0x801dcdf8` | `0x801e1828` | `0x80010d30` |

Not known: which slot overlay (A1 / A3) goes to which base. Inferred: a fit of in-overlay `jal` targets onto `addiu sp, sp, -n` prologues gives the stage code at `0x801dce04` (base + 0xc; PAL's code starts at base + 4).

Mode overlays PAL -> JA at those bases (`decomp/map_ja/<OVERLAY>_functions.tsv`): ADVER 8 relocated, 14 changed, 61 PAL-only, 69 JA-only; SELECT and SELECT2P 2 changed, 33 PAL-only, 34 / 35 JA-only; VIEW 5 and ENDING 4, all changed. The selects and most of ADVER are a different program.

## Addresses placed by hand

`decomp/map_ja/anchors.tsv` (each with its basis): the stage, dancer and chart tables; the libgpu `SetPoly*` / `SetSprt` / `SetTile` / `SetLineF2` setters (each the only `li len; sb +3; li code; jr; sb +7` body with its pair; the Japanese library has six more: codes 0x50, 0x68, 0x70, 0x74, 0x78, 0x7c); `MoveImage` `0x80049adc` (it passes the "MoveImage" string to the debug print, as PAL's does); from the stage overlays' aligned references, `frame_dt` `0x80075f00` (38 references), the overlays' frame counter `0x8006f63c` (4) and `score_tier` `0x8006f638` (21; 8 other references read `0x8006eacc`, inferred to be `score_tier_prev`). `score_tier_prev` `0x8006eacc` (the 8 other references, and the EXE's three stores at `0x80034d0c` / `0x80036dc4` / `0x80037420` as PAL's three stores to `0x80097a28` at `0x80037b7c` / `0x8003a238` / `0x8003a7f4`).

## The front end and the HUD

- **The option screen** (`ADVER.DBI`): page handlers `0x8009cb44` / `0x8009dd4c` / `0x800a0834` from the table at `0x800a616c` (PAL `0x800aec94`); see "The option screen" below.
- **The Dance View** (`VIEW.DBI`): the move names, ids, beats and presets at `0x8009af18..` (PAL `0x8009fdec..`, one shift; found by content). The payload ends there: no position tables, and the EXE has none of PAL's label strings.
- **The credits** (`ENDING.DBI`): 141 records `{x, y, 0, string}` at `0x80099fe0`, from "BUST A MOVE STAFF"; the font `{u, v, w, h} x 96` at `0x80099e60`. `ENDING.BPE` has three emblems (entries 4..6) and the portraits after stri at 7..15. Read from the real credits (mode 25, overlay 4): the text scrolls at half PAL's speed, `y = 0xf0 + record y - counter / 2` (`0x80099a48`, the counter `0x8018e8d8`), from x 0xa2; the pictures change every 0x294 vsyncs (NTSC-U's); the song is XA 0xf; it leaves on Start or the song's end (no scroll-end flag). The engine halves the scroll (`game/credits.c`).
- **The battle HUD:** the banners keep their rectangles as immediates in each function, no per-language tables: for example READY (`hud_banner_c` `0x80024888`) x 0xc6, y 0x78, v +0x70, w 0x74, h 0x11; the v values equal PAL's, the widths differ (other art). The countdown and stage digits' u at `0x8005124c` (10 bytes), their width an immediate (20). The name banners `{u, v, page, row, w}` x 14 at `0x80051258`, the combo glyphs at `0x80051220`, the stock frames at `0x800511d4` (PAL's bytes). The messages at `0x80051324`: MISS, DANCIN!, ATTACK!!!, OOPS!!!, INPUT MISS (PAL has three).
- **Archives:** `G_COMMON.DFS` entries 1..5 equal NTSC-U's placement (no entry 6); `MODESEL.DFS` and `OPTION.DFS` hold one language's sheets; `ST_SEL.BPE` has two label sheets (16, 17) where NTSC-U has five, so its noise is 18 / 19 and its stage pictures 20..30; `M_LOGO.BPE` lacks NTSC-U's last logo.
- **Library:** `GetTPage` `0x800489a4` and `SetDrawMode` `0x80048eac` test `GetGraphType` (`0x80049638`, a byte at `0x8005c754`) first; `GetClut` `0x80048a74`; the font faces at `0x80075588` (`text_font_setup` `0x8001c7d8`).

## The rules

Read against NTSC-U (PAL's code at 60 Hz, so the 50 Hz adaptations drop out), function by function, comparing the constants each computes with (arithmetic and compare immediates, shift amounts; addresses and stack frames left out), then the differing hunks with registers and addresses normalised.

- **The rule data is PAL's:** the ladder, the miss clips, the level thresholds, the win reactions, the combo effects, the attack clips, the signature moves, the matcher's slot masks and the arctangent table are byte-equal; the move records, the free / turn lists and the movesets are equal but for their relocated pointers (the step records word for word).
- **The same constants:** `pad_matcher`, `pad_match_sequence`, `steal_take`, `steal_transfer`, `ai_decide_move`, `ai_continue_move`, `ai_pick_chain_move`, `ai_try_attack_easy`, `beat_handler`, `move_level_info`, `move_row_index`, `player_reset`, `battle_prep`; `rand_` is identical.
- **Different code, the same rule:** `score_active_turn`, `attack_promote`, `beat_table_build`, `mode13_skip_check`, `reaction_dispatch`, `pad_sample` (pad records walked by a 0x22 stride instead of indexed), `end_machine`, `dancer_state_machine` (the 60 Hz values, as NTSC-U's): the hunks are register allocation, merged tails and index arithmetic. `mode13_exit` stores the next mode as 29 where PAL stores 31: the Japanese mode numbering.
- **The one rule difference: a rejected move.** An attack or a special tried too late in the beat (`beat_countdown + 3 < 8`) is rejected on both. PAL and NTSC-U set `PF_REJECTED | PF_MOVE_ARMED` (`0x900`, NTSC-U `0x80022200` / `0x80022330`) and their miss handling plays clip `0x7c` for it (`andi 0x100` at `0x80022718`), the armed miss costing a fifth of the gauge. The Japanese `score_move_result` sets `PF_REJECTED` only (`ori 0x100` at `0x8001fd44` / `0x8001ff18`) and its miss handling has no `0x7c` branch, so the miss is an unarmed one: `-0x300` and the idle command. `cpu_player_update` clears `0x106` on PAL, `0x6` on the Japanese edition (whose `end_machine` clears `0x100` instead): nothing else reads the bit there. The engine follows it per edition (`game/scoring.c` `rejected_flags`, `tests/test_scoring.c`).

## Reading the real game's front end

The Japanese idle screens are read with pcsx-redux (`tools/trace/fe_probe.lua`, from the main menu with Circle taps or a poked scene change; the mode word is `0x80075ecc`; the pending-OT words `0x80098748` / `0x8009874c`, the start tags `0x80062b14` / `0x80068b14`), which dumps RAM at chosen frames; `tools/overlay/ot_packets.py` walks the frame's ordering table and prints its packets in draw order. The scene-change pokes: next mode `0x80086164`, overlay `0x80088680` (5 the menu and options, 2 the 1P select, 3 the versus), scene kind `0x8006e9fe` (1 ladder, 2 versus, 3 practice, 4 Dance View), mode `0x80075ecc` = 29; the option screen's GAME page by its next-page word `0x800a742c` = 2. The Dance View needs a clear first (`record_cleared` `0x8004e06c`, the bytes the main menu sums) and loads for about five seconds.

The engine's frames are dumped with `BUST_POLY_DUMP=auto` (a dump per automation `shot()`, `--disc` the Japanese tree) and compared with the real ones by `tools/overlay/fe_compare.py --dy -8` (textured rectangles by position, size and window; the engine's 256-line frame carries the 240-line screens 8 lines down). The differences that remain are the port's additions (the bottom bar replacing the legends, the noise drawn over the whole frame, the sliders' values).

## The main menu

- **The mode table** is at `0x8004e09c` (PAL `0x80051c48`), the same numbering as PAL's: 9 / 10 the main menu (ADVER `0x80098d88` / `0x80099004`), 19 / 20 the option screen (`0x8009c5f8` / `0x8009c7e0`), 25 / 26 the credits, 27 / 28 the ending movie; mode 29 is the overlay loader (PAL 31).
- **Confirm is Circle** (pad bit 13): Cross (bit 14) does not take a menu row. The engine's menus confirm on Circle on this disc until the player chooses (`settings.c` `bust_settings_menu_confirm`).
- **The art:** `MODESEL.DFS` holds five entries (the sound table, `Titlebar.TIM` entry 1, `noise0/1` entries 3 / 2, one `Font.tim` sheet entry 4 with 10 palette rows), PAL's nine (five language sheets). The band is four 128 x 41 sprites at y 0 from `Titlebar.TIM`: v 0 at x 0, 128, 256 and v 41 (the logo's quarter) at x 384, none mirrored (PAL's pattern is v 0, v 41, then those two mirrored). The header is two words of the sheet, 20 high at y 17: (12, 17) u 0 v 84 w 121, (139, 17) u 0 v 21 w 138, palette row 1.
- **The rows** are 30 apart from y 64 (240 lines; NTSC-U's pitch), the sheet's palette 6 on the cursor, 7 otherwise, brightness 48 when not offered: row 0 (128, u 168 v 178 w 20) + (148, u 0 v 161 w 237); row 1 (124, u 192 v 178 w 28) + (152, u 0 v 161 w 237); row 2 (174, u 0 v 178 w 164); row 3 (191, u 0 v 212 w 131); row 4 (156, u 0 v 195 w 201), all 17 high. The gold frame is PAL's (10 px outside the row's windows); its real LineF3 pairs run (119, 59)..(394, 85), 27 high (PAL's 28).
- **The animation** is PAL's: the noise fades in (brightness 6 -> 128 over 36 frames), the header slides in from x 512 (489, 412, 209 at frames 36, 40, 45), then the rows drop in.

The engine draws these (`app/frontend_draw.c` `menu_head_ja`, `menu_row_ja`, `draw_band`) at the real coordinates 8 up (the band where PAL's is): rows 30 apart from 56 (`layout/ja.bdat` `[menu]` `rows_end = 176`, `row_pitch = 30`), the cursor's gold frame 27 high.

## The option screen

Other code than PAL's, the same rows. Read from the disassembly, the real game's GPU dumps (`fe_probe.lua PROBE_GPU`, text pass included) and the engine's extraction.

- **Modes:** 19 `0x8009c5f8` (loads `dfs1\option.dfs` into the materials at `0x800a6018`, 0x30 a record: 0 `Titlebar.tim` entry 1, 1 `Option.tim` entry 2, 2 `Font.tim` entry 3, 3 / 4 `noise0` / `noise1` entries 5 / 4; cues XA 0xc; copies the live values), 20 `0x8009c7e0` (frame_dt, the test music's XA restart, then the page's handler from `0x800a616c` with font 2 stored at `0x80075d78`, then the noise at y 41, 512 x 199).
- **Pages:** 0 `0x8009cb44` (three rows: SOUND, GAME, and the way back to the menu; an EXIT label at the bottom), 1 SOUND `0x8009dd4c`, 2 GAME `0x800a0834`. There is no memory-card page. State (BSS): page `0x800a7428`, next page `0x800a742c` (a handler opens its page when they differ), cursors `0x800a745c` / `0x800a745e` / `0x800a7460`, frame counter `0x800a7434`, dt `0x800a7448`; SOUND's copies alt song `0x800a746c`, mono `0x800a746e`, music volume `0x800a7470` (from `0x8006ead4`), test track `0x800a7472`, master `0x800a7474` (from `0x80075f20`), SE TEST `0x800a7476`, the entry values kept at `0x800a744c` / `0x800a7450` / `0x800a7454`; GAME's difficulty `0x800a7464` (from `0x8006ecc0`), prompts `0x800a7466` (from `hud_prompts_on` `0x8006f630`, 1 = ON).
- **SOUND** rows 0..7: VOCAL / INSTRUMENTAL (y 55), STEREO / MONAURAL (71), VOLUME and its bar (88), TEST and the track's label sprite (103), VOLUME and the master bar (128), TEST and the SE name in font 3 at (254, 143) (143), DEFAULT (165), EXIT (212), and a legend at the bottom (y 210..223: the Circle icon and OK, the Cross icon and CANCEL). A value's word is palette 6 when chosen, 7 otherwise (`7 - bit`). The bars: a 2-px line from x 258 to 258 + value (yellow at y 91, music `0..0x7f`; red at y 131, master / 32), the thumb (Option.tim u 44 v 217, 4 x 8) at x 256 + value, y 88 / 128. The tables: test tracks' XA channels `0x800a613c` (PAL's 12), the tracks' label windows `0x800a6198` (8 bytes a track), the SE names `0x800a61f8` (37 pointers, one language).
- **GAME:** difficulty EASY / NORMAL / HARD (y 98, x 100 / 196 / 332), prompts ON / OFF (y 162, x 146 / 306), EXIT.
- **The look:** each page is a frame of small Option.tim sprites (2 x 8 sides, 8 x 2 tops, 8 x 8 semi-transparent corners) round black half-transparent quads (`F4` semi), the cursor's row in palette 243 against 244; page 0's cursor is a yellow (255, 255, 0) frame 10 px outside its row, as the main menu's.
- **EXE helpers:** `text_put_string` `0x8001c334` (row, string; the row's x / y at `0x8006d2a0 + 0x80 * row + 4 / + 6`), font `0x80075d78`, palette `0x80075f10`, packet pointer `0x80052a74`, the font faces at `0x80075588` ({u, v} of fonts 0..3: (0, 40), (0, 0), (64, 40), (72, 80)), the glyph tables at `0x800509a4` + 0x1e4 a font.

The engine extracts the pages as PAL's: `extract/extract_ui.c` (`opt_edition`) runs each handler per state in the emulator and keeps its packets and texts (the panels' flat quads and the semi-transparent flag included); the whole Japanese page sits 8 up like its other screens (`extract_ui.c` `OPT_DY`). The option screen's pages are the port's OPTIONS list, SOUND and GAME pages (`../engine/MENUS.md`), which draw no Japanese panels: SOUND's plates are plain there.

## The 1P select

The same composition and intro as PAL's (the noise fades in, the band slides in from the right, the shake, then idle), its own sheet and its 240-line geometry. Read on the real game's GPU dumps at the idle select (`fe_probe.lua PROBE_MODE=12`).

- **Art:** `SELECT.BPE` has PAL's entries; its sheet (entry 4) is 256 x 256 with 10 palettes, other windows; the curtain and the right picture (entries 5, 6) are 204 high (PAL 228).
- **Geometry** (its own y): band y 0, header words (12, 17) u 0 v 63 w 216 and (234, 17) u 0 v 21 w 139, 20 high, palette 1; body from y 41, 199 high; the list's top piece (184, 41) u 0 v 105 140 x 24, a piece a row (u 0 v 129, 18 high) at the name - 5, the bottom piece u 0 v 147 140 x 13, names at y 52 + 18 i, no separators; the frames yellow 30..162 and red 347..481 x 51..216; the 1P tag (126, 55) u 216 v 64 32 x 9 palette 4; the portrait mirrored, 91 wide, x 50..141, y 42..226; the emblem 40 below its curtain's edge; the connector's stub at y 121. Taken 8 up (its band at the frame's top as PAL's), these are NTSC-U's values with the body's top at 33.
- **Names** (x, u, v, w, 9 high) by slot: (223, 136, 0, 65), (216, 136, 9, 78), (210, 160, 54, 90), (217, 144, 18, 76), (216, 128, 93, 79), (205, 144, 27, 101), (223, 160, 45, 64), (214, 160, 36, 82), (216, 128, 84, 78), (206, 144, 146, 99); palette 0 on the cursor, else palette 3 drawn semi-transparent.

The engine: `engine/scripts/data/layout/ja.bdat` `[select]` gives the Japanese values (`../engine/LAYOUT.md`). The frame's last 24 lines (under the 240-line art) are filled with the select's noise.

## The versus select

PAL's composition, its own art and 240-line positions (the real game's GPU dumps).

- **Art:** `ST_SEL.BPE` entries 1..14 the cells (PAL's mapping of cells to entries), 15 the band, 16 an icon sheet (the legend's buttons), 17 the label sheet (PAL's five language sheets are 16..20), 18 / 19 the noise, 20..30 the stage pictures.
- **Positions** (its own y): cells 52 x 32 at x 26 + 68 k, y 51 (top row) and 89; the name groups' panels x 13..165 and 346..498, y 126..209 (group x 22 / 355 as PAL's, names from y 131, 13 apart); the stage picture (179, 127) 154 x 64; the P1 / P2 tags 24 x 8 at u 184 / 208 v 240, palettes 8 / 9, 10 above their cell; the header words (16, 17) u 0 v 0 w 133 and (155, 17) u 0 v 21 w 139, 20 high; the legend (the Circle and Cross icons from entry 16, OK and CANCEL) at y 197..216.
- **Names** (dx from the group's x, u, v, w), drawn semi-transparent in palette 0: left (35, 136, 0, 65), (28, 136, 9, 78), (22, 160, 54, 90), (29, 144, 18, 76), (28, 128, 93, 79); right (17, 144, 27, 101), (35, 160, 45, 64), (26, 160, 36, 82), (28, 128, 84, 78), (18, 144, 146, 99).

The engine draws these 8 up, as the 1P select (`layout/ja.bdat` `[versus]`); the legend stays out (the port's bar).

## The round

Read on the real game's GPU dumps of a ladder round (`fe_probe.lua PROBE_MODE=14`, every 20 frames).

### The loading page

- **Loading page** (the loader around `0x800380d0`, drawn once; its text pass every frame): PAL's pieces, its own places. Black tiles at y 0..30, 110..130, 210..240 (PAL's); player 1's art (10, 30) and player 2's mirrored FT4 x 318..501, y 130..209, the gradients from y 30 / 130 (all 8 above PAL's); the names centred on x 384 / 128 at y 59 / 159 (10 above); the labels at their own size: the centre one 68 x 24 at (222, 108) (the JA label TIM, PAL's 156 x 36), the bottom one 192 x 9 at (30, 216); "STAGE" and the number in font 2 palette 4 at (342, 16) / (456, 16) (`0x800381ec`: the number string from the table `0x8005537c`).
### The round's HUD

- **HUD:** NTSC-U's heights (stock icons y 22, plates 0xc5, the names y 0xcd); the names in font 2 (palette 6 / 8), not banners; the prompt rows (y 100) and the level icons as PAL's. The stock icons are 22 x 13 at y 22, the name plates 176 x 27 at y 197, the names font 2 at y 205.
- **The round banner:** STAGE (118 x 17, u 0 v 214) and the digit (u 30 v 197) at y 120, centred over 0x9e for one digit (x 177), the digit at + 0x8a (a label-digit gap of 20; PAL 12, NTSC-U 8), then READY (198, 120) 116 x 17 (u 0 v 112), GO (218, 120) 76 x 17. The digit sprite of `hud_round_banner` is 0x1e wide, the 1 0x14 (`0x8002540c`..`0x80025424`), 8 and 9 a row lower, as the countdown's; a second round's STAGE therefore sits at x 172 with its 2 30 wide at 310. Timing (music clock): STAGE from 72..122 to 322, READY by 372 to 572, GO by 622 (sampled every 50 ticks).
- **The round's end** (a whole lost round): YOU LOSE (172, 120) 168 x 17 (u 0 v 180), CONTINUE? (160, 100) 192 x 17 (u 0 v 231) with its digit centred at y 130 (`hud_countdown` `0x80024cbc`: 30 wide, the 1 20 wide; u from the table `0x8005124c` [0, 30, 50, 80, 110, 140, 170, 200, 120, 150], digits 0..7 at v 197, 8 and 9 at v 214), then GAME OVER (159, 100) 194 x 17 (u 0 v 146); the widths are the immediates the engine reads. The digit steps once per 100 vblanks: digit 9 at music clock `0x80075680` = 221, 5 at 621, 1 at 1021, the mode's end at 1356, so the count starts near 156 and runs 1000 vblanks, the tail 200. The engine steps it once per game frame (two ticks of its vblank battle tick). No WINS banner appears in a lost ladder round (the leader's name banner is drawn for a human ahead only).
- **A won round** (player 1's `score_word` `0x80075f08` poked to 40000 before the song's end): the name sprite (158, 100) 92 x 17 (u 0 v 184, the dancer's page, CLUT row 1; the name table `0x80051258` entry 0: w 92, row 1) and WINS! (250, 100) 104 x 17 (u 0 v 163, the immediates `0x80024ff4` / `0x80025028` / `0x80025048`): the word follows the name with no gap (PAL 12, NTSC-U 8), the pair centred ((512 - 196) / 2 = 158). The engine: `layout/ja.bdat` `hud_art.wins_gap = 0`.
- **The first round's opponent** is the ladder row the round draws at random (`0x80068750` on PAL): a run may draw any row, which is not an edition difference.

The engine: `app/loading_page.c` (the Japanese column), `app/hud_art.c` (the gap). It draws the Japanese HUD at the real heights + 8 (the stock icons, plates and names; the beat markers and prompt rows at +8 as well; `../engine/REGIONS.md` "One layout for both editions"), the banners at the engine's +8 centring with x and window as read here.

## The Dance View

- **Labels:** its VIEW.DBI carries them (ROUTE `0x80098924`, `NO:%2d` `0x8009892c`, SPEED `0x80098934`, CAMERA `0x80098940`, `NO:%2ld` `0x80098948`, RANDOM `0x80098950`, MOVE `0x80098958`, DISPLAY `0x80098968`, OK `0x80098970`, ZOOM OUT `0x80098974`, ZOOM IN `0x80098980`, BACK `0x80098988`), with the move names before them (`0x8009875c..`).
- **Places** (240 lines): the step list "---" at x 32 from y 40, 10 apart (font 2, palette 0 on the cursor, 1 otherwise); the arrow (16, 39) 14 x 11; the labels at x 364, y 40 / 80 / 120 / 160 with their values 10 below (PAL 14); the bottom row: the Triangle icon (76, 210), DISPLAY (100, 212), the ON / OFF plate (232, 209). The arrow on the value rows (the cursor moved up through them): x 348, y 44 / 84 / 124 / 164 for the preset, speed, camera and free-camera rows (PAL's 54..174 less 8, 2 higher).

The engine reads the labels (`extract_ui.c`) and draws these places centred + 8 (`layout/ja.bdat` `[dview]`, the arrow rows as `arrow_values`). It keeps the Japanese table: the content's move names are empty (the EXE's own text), which `content.c` `view_defaults` reads as no table; an empty name alone takes the engine's name of its move id.

## Practice

The real game's practice (main menu row 2, the select, Circle; GPU dumps). The same words and rows as PAL's, at PAL's places 8 higher (240 lines), with the x's as immediates in the code (one language) rather than tables: the level select's PRACTICE (0xb4, 50) and SELECT START LEVEL (0x6e, 80) (`0x80030ee8`), the level (248, 100); in play LEVEL / POINTS / REST BEATS at x 250 * side + 0x1e, y 50 / 90 / 130, their values at + 0x46, 15 lower (PAL + 0x14 / + 0x3c); MISS (font 1, (92, 186)) is the HUD's `hud.miss`; the result: RESULT (0xc4, 0x28) (`0x80031364`), the rows at x 0x32, y 0x4b / 0x5f / 0x73 / 0x9b, their values at x 0x180, RETRY x 0x50 and QUIT x 0x15d at y 0xc3. The engine takes these x's (`app/practice_screen.c`) at +8.

The choice's tile (disassembly, `0x8003169c`-`0x800316dc`): a TILE `{x = (choice << 8) + 0x49, y 0xc0, w 0x6e, h 0x10}`, colour (0, 0, 0xff), blend byte 0 (the average), drawn through `0x8003495c`, the choice the byte `0x80086138`; so the RETRY side's tile starts on RETRY's x less 7 (0x49), where PAL's starts one left of it (`retry_x - 1`); its width and the QUIT side's x are PAL's English values (0x6e = 94 + 16, 256 + 73). The engine takes the RETRY side's offset from `layout/ja.bdat` `practice.result_choice` (its ninth value: 0, PAL -1).

## The pause

The real battle's pause (Start in a ladder round; GPU dump): a grey tile (196, subtractive, ABR 2) at (181, 70), 150 x 50; the cursor a blue (0, 0, 255) tile at half (ABR 0) at (186, 77 + 20 * row), 140 x 15; RETRY (211, 80) and QUIT (211, 100) in font 2, palette 0, both left-aligned at 211 (PAL centres each from its language's table). The engine draws it so on the Japanese disc (`frontend_draw.c` `bust_pause_draw`, `layout/ja.bdat` `pause.ja`), at PAL's heights.

## The music

The song table at `0x800553f4` (PAL `0x80059c40`): 32 words, the lengths in seconds of the four files' 32 channels (song i in `DANCEXA<i/8+1>`, channel i % 8), against PAL's 40 (five files). Songs 1, 3, 7 and 10 last 129, 114, 148 and 164 s (PAL 130, 115, 146, 166): the takes whose channels differ in content. Songs 30 and 31 are listed as 10 s; they are not the menu's and the selects' songs: `DANCEXA4` channels 6 and 7 are 676 sectors each, byte-identical to song 14's (`DANCEXA2` channel 6, the finale), so playing 0x1e on this disc plays the finale, cut at 10 s. The menu cues XA channel 0x1c (ADVER `0x80098e14` `xa_cue_channel` = JA `0x80039864`, then `xa_open` `0x80039678`, both with 0x1c), the 1P ladder select and the versus select 0x1d (SELECT `0x80098a1c`, SELECT2P `0x800989bc`), the other selects and the option screen 0xc (SELECT's default, ADVER `0x8009c67c`): songs 28 and 29 are the menu's and the selects' 124 s tracks (disassembly and sector compare). The engine follows it (`game/frontend.c` `bust_fe_song`) and plays the edition's table (`format/xa.c` `bust_xa_song_of`, from the content's `music.bdat`: `../formats/Audio.md` "The engine's side"). Every chart ends inside its song (start + span at 59.8173 Hz; margins 0.6 to 13.5 s).

**The takes compared.** The engine's `--xa-export` of both discs (the Japanese XA as raw sectors from the `.bin`, `tools/formats/xa_raw_extract.py`); each 2-second window of the Japanese song is aligned on its own to the PAL song's within a few seconds and gain-matched, and the residual's energy is compared with the window's.

- Songs 12 and 14 and the 12 INSTRUMENTAL alternates (16..27, the SOUND page's INSTRUMENTAL) are byte-identical on both discs, so the backing tracks are the same and the differences are in the vocal songs 0..11.
- Songs 0, 2, 6, 9, 11 and 13 (and 15) are the same recording (residual -18 to -31 dB, the encoding's).
- Songs 1 and 3 are the same but for a few windows at cuts (another edit, 6 and 3 s shorter); song 8 is the same but its last 8 s.
- Song 4 (KERY's) and song 10 (KAPO's) have the same backing with long sections differing at -2 to -6 dB, the difference centre-panned (mid over side 13 to 16 dB): another vocal over the same track (46..86 s of song 4; 10..66 and 116..158 s of song 10, the stretch between identical).
- Songs 5 (SYOW's) and 7 (KITY's) differ throughout (residual about 0 dB) with the same harmony (pitch-class profile correlation 0.94 and 0.97): other recordings of the same songs.

So 4 songs carry other vocals and 3 other edits. Song 7 plays Japanese vocals in the engine; from recordings of the release, songs 5 and 10 have Japanese vocals and song 4 Japanese singing with the English rap of the other editions (which fits its differing sections only). The engine plays each edition's own takes through the edition's song table. The export stops at the last XA file instead of failing on a missing fifth (`app/audio_export.c`).

## The movies and the logos

The twelve STR movies (the opening and the eleven endings) decode completely in the engine, 0 undecodable frames, with the same frame counts and audio lengths as NTSC-U's (the opening 604 frames, 40.3 s); their bytes differ (not examined). There is no logo movie (NTSC-U's `989STUDI.STR`). `M_LOGO.BPE` holds four logos (eight half-pictures) where PAL and NTSC-U have five; the engine shows four (`game/logos.h`).
