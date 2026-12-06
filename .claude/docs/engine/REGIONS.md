# Regions: the PAL, NTSC-U and Japanese discs

How the engine runs each edition: the PAL disc (`SCES_013.13`), the NTSC-U disc (`SCUS_942.63`) and the Japanese disc (`SLPS_012.32`). What differs between the discs is reverse-engineered in `../decomp/ntsc.md` and `../decomp/japan.md`. Code: `engine/src/game/region.[ch]`, `region_map.c` (generated), and the call sites named below.

## Detection

`bust_region_detect` runs when the assets open (`bust_assets_open*`, `format/assets.c`). It looks at which boot file the disc tree or pack holds: `SCUS_942.63` means NTSC-U, `SLPS_012.32` the Japanese edition, `SCES_013.13` (or none of them) means PAL. The region is process-wide. The engine logs `disc: NTSC-U (SCUS_942.63)` at start.

## A player's dump

Either edition runs from the player's own dump with no preparation (`app/main.c` `disc_from_image`):

- **The dump as given:** `bust_a_groove "Bust a Groove.cue"` (or `--disc`, or `$BUST_DISC`; a `.cue`, a raw `.bin`, a cooked `.iso` or an extracted tree; a bare path is the disc, so dropping a dump on the program works). An image is extracted once, every language kept, to `<data dir>/discs/<image name>/`; a `.extracted` stamp marks it done, so an interrupted extraction is redone. A cooked `.iso` gets a warning: it has no music or movies.
- **The content:** extracted on the first run to `<data dir>/scripts/<image name>/` (`script/content.c` `default_dir`: a tree inside `disc/` or `discs/` keeps its content under the sibling `scripts/<tree>`), so the editions never share it.
- **Later runs:** an interactive run records the disc in `<data dir>/last_disc`; a run with no disc uses it. Headless, automation and screenshot runs leave it alone.
- **A pack:** `bustpack pack --disc <either dump>` holds the edition's boot file, so a pack run detects it.
- **The languages:** the PAL disc carries and runs E F G I S. The NTSC-U disc carries all five languages' files and EXE texts, and its own language menu has two rows (E, S). The engine offers all five there too (`region.c` `bust_region_has_lang`, `LANGUAGES.md`). Its Spanish is PAL's word for word (`../decomp/ntsc.md` "Spanish and the other languages"), so the LANGUAGE row keeps one ESPANOL, no per-edition variant, and it is drawn with PAL's layout. The Japanese disc has one language.

## The battle's intro timing

**INTRO POSES (GAME page):** AUTO (the disc's edition, the default), EARLY (PAL's) or LATE (NTSC's). The settings file writes `intro_poses` only for PAL / NTSC. The ready clip starts 0x1db vblanks of the chosen edition before `pre`, converted to the disc's ticks (`bust_battle_intro_ticks`, `app/battle.c`); the round banner's window (`pre - 0x1db` to `pre - 0xeb`) follows. NTSC's 7.94 s is the longest intro pose of all the dancers ending on the beat; PAL's 9.55 s ends them early. The clips play at the same speed in seconds on both (0.6 × 49.75 ≈ 0.5 × 59.82 frames a second), so the choice works on either disc. `tests/test_region.c`: 571 ticks for PAL poses on NTSC-U, 395 for NTSC poses on PAL.

`dancer_intro_machine` (`decomp/c_80022958_turn.c`) has no NTSC-U branch: the ready clip starts at `pre - 0x1db` ticks on both, `pre` being the first beat less one beat. The charts are in each edition's ticks, so the same lead is shorter in seconds on NTSC-U. FRIE: the ready clip starts 0.38 s into the music on PAL (tick 19 of 49.75 a second), 2.01 s on NTSC-U (tick 120 of 59.82); the dancers idle 1.6 s longer. The engine does the same (`INTRO_READY_LEAD`, `app/battle.c`).

Read on the real NTSC-U disc: pcsx-redux, `tools/trace/fe_probe.lua` to the first ladder battle (mode 14) watching `music_clock` `0x80097a68`, player 1's and 2's `countdown` (`player_state` `0x80068758` + 0xa, stride 0x14) and `beat_times[0..1]` `0x80068458`: beat_times 0x2ee / 0x30d, so `pre` = 719; player 1's countdown goes 2 -> 3 (the ready clip) at music_clock 0xf4 = 244 = 719 - 0x1db exactly.

**A ready clip longer than the lead.** The disc's dancers all fit. A dancer of the content's own whose ready clip is longer starts it earlier, as early as its length, so that it ends at the dance clip (`pre + 5`). The first beat waits (`bust_battle_fit_intro`, called when the clips are bound and when a chart is bound): when the longest ready clip of the two would have to start before the intro machine reaches it (tick 6), the chart's start tick (every beat with it, the prompt stream counting beats) moves later by the difference, rounded to an even tick, at most 30 s (`INTRO_MAX_S`; a longer clip is played faster). The round's song is started and taken off the mixer until the clock reaches the wait (`main.c` `start_round_music` / `release_round_music`), and the catch-up to the music adds the wait back (`bust_battle_music_behind`). Example (a glTF FRIE on the debug stage, a 400-tick ready clip against 230 ticks before its first dance clip): `the first beat waits 176 ticks`, the ready clip from tick 6 at its own speed, the song from tick 177. The start cue and its fade stay at the edition's lead.

The boot movie: NTSC-U's `989STUDI.STR` is STR version 3 (`../formats/Str.md`) and decodes.

## Addresses

Every EXE and overlay address in the engine is PAL's. `bust_ra(pal)` turns one into the current edition's; under PAL it returns the address unchanged.

- **The table:** `tools/editions/gen_region_map.py` generates `region_map.c` from the maps in `decomp/map_ntsc/`. It is a list of sorted `{pal_lo, pal_hi, ntsc_lo}` ranges with a binary search, built from:
	- identical and relocated functions;
	- each changed function's entry, plus the aligned runs inside it;
	- the aligned data blocks and the read-only data before the first function (strings);
	- the globals paired in the code, with the gaps between same-delta neighbours filled.
- **Slot and stage overlays** (`0x801da000..0x80200000`) are shifted by -0x78.
- **Mode overlays:** each has its own table. Use `bust_ra_ovl(BUST_OVL_ADVER, ...)`, etc. Their BSS moves with the image end. They install at `bust_region_mode_overlay_base()`: `0x8009cca8` on PAL, `0x8009cc50` on NTSC-U.
- **Unmapped addresses:** an address the map does not cover comes back unchanged and is logged once (`region: the PAL address ... has no NTSC-U equivalent`).
- **Regenerating:** `python3 tools/editions/gen_region_map.py proprietary/re/ntsc/map proprietary/disc/pal/SCES_013.13 proprietary/disc/ntsc-u/SCUS_942.63 engine/src/game/region_map.c`. It needs the maps that `tools/editions/exe_map.py` writes under `proprietary/re/ntsc/map*`.

The rules for using it:

- **EXE reads** (`game/exe.h`): every `bust_exe_*` read translates its address, so the 114 PAL-address call sites read the same tables. A pointer stored in the image is the edition's own address, so one that is followed must be read with `bust_exe_ptr`, which turns it back into PAL's (`bust_ra_pal`). This is done in the rule tables, the pause and practice strings, the front end's strings and the content's chart and file tables.
- **The emulator** (the extractors): an address the host code writes as a literal is PAL's and goes through `bust_ra` (or `bust_ra_ovl`). This covers a load base (`BUST_OVL_STAGE_LOAD`, the slot overlay's `LOAD_AT`), a table read, an entry point, a hook compared with the pc, and a native range. An address read back out of emulated memory is already the edition's and is used as is. An offset into a stage or slot overlay (`addr - BUST_OVL_STAGE_BASE`) is the same in both editions, because those overlays keep their layout.

Content extracted from the NTSC-U disc through the translation matches PAL's in the dancers, moves, floors, lights, palettes, animations and tables. It differs in the charts' start tick and span, and in the front end's layout, which NTSC-U lays out differently.

## The clock

The game ticks at the console's vblank, one clock for both editions (`BUST_TICK_HZ` = `bust_region_vblank_hz()`, `game/beat.h`): the GPU clock over the cycles of a frame. That is PAL 53.203425 MHz / (3406 x 314) = 49.7468 Hz and NTSC 53.693175 MHz / (3413 x 263) = 59.8173 Hz. The charts were authored at these rates. Fitted against the twelve songs, the PAL charts lock to 49.749 ± 0.004 Hz and the NTSC-U ones to 59.825 ± 0.005 Hz, while a flat 50 Hz drifts more than a beat over a song (`../mechanics/Timing.md` "The tick rate").

- **Game clock:** the platform paces game frames with a fractional microsecond period (`platform/sdl.c`), so whole periods accumulate without rounding. The draws locked to the game follow the same period.
- **Ticks and seconds:** `BUST_TICKS_PER_SECOND` (BPM, bar seconds, the music sync's ticks) is `BUST_TICK_HZ`. So are the logos' pacing and the default beat with no chart (64/3 ticks PAL, 128/5 NTSC-U).
- **Display rate:** `BUST_FRAME_RATE` / `bust_region_hz()` is the nominal 50 or 60, for the render-rate settings only. The FRAME RATE row reads `60 (NTSC)`, and its lock paces the draws at the game's rate. The default is 60, unlocked, on every edition (`BUST_RENDER_RATE_DEFAULT`): the settings exist before the disc is read.
- **Charts:** they come from the EXE, so they arrive in the edition's ticks. FRIE's tempo is the same song on both discs.

## The edition's constants

`BUST_BY_REGION(pal, ntsc)` picks between the two values:

| what | where | PAL | NTSC-U |
|---|---|---|---|
| clip direct rate | `app/battle.c` `DIRECT_RATE` | 0x9999999 (0.6 a tick) | 0x8000000 (0.5) |
| two-part move's queued clip | `app/battle.c` | `frames * 10 / 6` | `frames * 2` |
| finale cheer: start, length | `app/battle.c` | 0x5d, 0x2e9 | 0x71, 0x37f |
| camera path direct rate, intro path | `game/camdir.c` | `-d * 6 / 5`, 250 | `-d`, 300 |
| demo battle | `app/main.c` | 0x5dc ticks, then the logos and the movie | 0x708, then the movie only |
| title idle, PUSH START blink | `game/frontend.h` | 0x5db, 0x1a | 0x707, 0x20 |
| logo stages | `game/logos.[ch]` | 50 ticks, Start skips | 60 ticks; the original has no skip, the engine's Start skips on both |
| boot | `app/main.c` | the logos, OPENING | `STR\989STUDI.STR`, the logos, OPENING |
| credits page, fades, scroll end | `app/frontend_draw.c`, `game/credits.h` | 0x226, 50 / 500, 0x186c | 0x294, 60 / 600, 0x1d9c |
| languages | `region.c` `bust_region_has_lang`, the LANGUAGE row | E F G I S | E F G I S (the original's menu offers E and S; the disc and the EXE carry all five) |

Constants the original keeps the same in both editions stay as they are, even though they are ticks and so run faster at 60 Hz. Examples: the camera director's 0x5d, the matcher's windows, the continue countdown.

## The picture

- **3D:** NTSC-U stretches X by 1.6 (`0x199a`) and draws 240 lines with the same projection distance. In the engine's 256-line frame that is PAL's framing zoomed by 16/15 on both axes. The view matrix carries both factors: X by `bust_orig_x_stretch()`, Y by `bust_orig_y_zoom()` (`app/camera.c`).
- **The panorama** runs the overlay's own math in screen pixels. NTSC-U's overlay is the same code, so the engine does what it does: it projects with the camera matrix (both factors removed) about NTSC's centre (y 120). Each finished point then comes into the frame as the 3D does: x as is, y × 16/15 (`app/scene.c` `pano_project`, `pano_frame_y`).
- **HIRO's live screen** samples the last frame's band at the overlay's own line: `capture_y = @imm(0x801e2540)`, 0x4f PAL and 0x47 NTSC-U. `stages/video_screen.lua` maps it, and the band's height, through `bust.view.screen_lines()` (256 / 240). The overlay's other change, a full-screen rectangle 0x100 -> 0xf0 high, is the whole frame either way.
- **2D:** the engine's hand-written HUD and menu positions are PAL's. NTSC-U draws most of them 8 lines higher on 240 lines, which is the same place once centred. Layouts extracted from the NTSC-U overlays (the option screen, the Dance View's camera icons) are moved down 8 (`extract/extract_ui.c` `Y240`), so the 256-line frame holds them where PAL's sit. Their own spacing differs from PAL's and is kept.
- **Full-screen art:** NTSC-U's title and logo halves are 240 lines (`../decomp/ntsc.md` "The art"). An NTSC TV shows those 240 lines over the whole picture height, so the engine draws them filling the 256-line frame (× 16/15), the way it frames the 3D (`app/frontend_draw.c`, the heights recorded at load in `title_h` / `logo_h`). Matched in pixels, the NTSC-U art is PAL's moved 8 lines down; drawing it centred with 8-line bars would be the pixel-for-pixel alternative. The other 2D art (select panels, song titles, HUD words) is drawn from the edition's disc at its own size.
- **The logos' order:** the disc decides it. NTSC-U plays the four company logos, then a panel of its own (the title's logo and its publisher's). PAL plays its publisher's card first. On NTSC-U the logo movie `989STUDI.STR` plays before them (`app/main.c`).

## The front end's layouts

### One layout for both editions

The engine lays out the front end as PAL does on either disc. NTSC-U's 240-line screens, centred in the 256, would leave 8 black lines over the header bands, gaps under the 1P select's shutters and list, and the HUD in a box. The battle HUD of NTSC-U and the Japanese edition is drawn at its own heights, centred (+8): the attack-stock icons at y 30 (their 22; PAL's 10), the level plates at 205 (0xc5; PAL's 215) and the names on them at 213 (0xcd; PAL's 223), the rest of the HUD being PAL's place already (`layout/intl.bdat` `hud.plate@NTSC-U` / `@JA`, `hud.stock@`, `hud_art.level@`). Every HUD sprite of the Japanese round's banner frame is at the real one + 8 (`../decomp/japan.md` "The round").

The values are data (`LAYOUT.md`): `engine/scripts/data/layout/intl.bdat` holds PAL's, with the NTSC-U disc's own in the comments, and the per-function differences are in `../decomp/ntsc.md`. What stays the edition's: the timing (`BUST_BY_REGION`), the 240-line title and logos (they fill the frame, PUSH START with them), the credits' picture offsets read from each disc, and the 3D's projection. `bust_gfx_set_view_y0` (a view's y origin, `tests/test_gfx.c` `test_view_y0`) remains in the renderer.

Layouts extracted from the NTSC-U overlays at run time (the option screen, the Dance View's camera icons) are moved down 8 (`extract/extract_ui.c` `Y240`), so the 256-line frame holds them where PAL's sit; their own spacing is kept.

**Checked against the original:** `tools/overlay/layout_dump.py` runs an overlay's draw functions on a RAM dump of each edition's idle screen (`tools/trace/select_intro_probe.lua`, `select2p_probe.lua`, `PROBE_MODE_ADDR` / `PROBE_SHIFT` for NTSC-U) and prints the sprites; the engine's own sprites come from `BUST_POLY_DUMP` with an automation `shot()`. Under the +8 centring every sprite of the 1P select (PAL 40, NTSC-U 30), the versus select (26) and the battle HUD (20: plates, stock icons, prompt row, level icons) is at the engine's position on both editions; the name list matches with the same texture rectangle; the main menu's header and band are at the original's places on both, and its rows match NTSC-U's exactly while PAL keeps the engine's own pitch (33, the original 36), which fits its extra row. The band and the noise pieces are drawn from the engine's own textures, split differently, at the same places. The title's wide-frame side strips sample the picture's own rows over the 256, as the halves do; the seam column equals the picture's edge on both editions.

### Not ported

- **The versus select's button legend** (0x800a0f60's tail, `../decomp/overlay_select.md`: the Cross icon and OK, the Triangle icon and the language's CANCEL word, at y 230 PAL / 214 NTSC-U, fading with the leave): its sprites are not drawn on either edition; the bottom bar takes its place and its two actions: CONFIRM, the menus' Cross, on the left and EXIT, the port's BACK, on the right (`frontend_draw.c` `vs_exit_bar`, `MENUS.md` "The bottom bar and the help").
- **Card menu:** the engine has its own saves.

### Option pages

Read on both real discs (pcsx-redux, `tools/trace/fe_probe.lua` with `PROBE_TAPS="110:6,120:6,130:3,420:14"` (SOUND) or `"...,420:6,440:14"` (GAME) and `PROBE_GPU=700`, the frame's packets by `ot_packets.py --gpudump`): the SOUND and GAME pages draw the same sprites with the same x, size and uv on both editions (101 and 38 sprites); only y differs. PAL: the band at y -8, the header words at y 6 (14 below the band); NTSC-U, on its 240 lines: the band at 0, the words at 16 (16 below the band), every row of the page 4 higher than PAL's, the EXIT row and its letters 16 higher (224 -> 208). The header words' x: SOUND 119 + OPTION 249, GAME 128 + OPTION 240 on both. The engine draws PAL's on both (the layout above); with the +8 centring NTSC-U's own would put the band 16 lower than the engine's, its words 18 lower and its rows 4 lower.

## The save's icon

`app/icons.c` reads the memory card header at the edition's address: `bust_ra(0x80055044)`, which is `0x80054ef0` on NTSC-U (the file offset is PAL's). It reads as many frames as the icon flag says: PAL one, NTSC-U three. `bust_icon_save_frame(a, k, out)` gives frame k, and the Steam icon is frame 0. NTSC-U's frame 1 is PAL's frame 0 (`tests/test_region.c`).

## The Japanese edition

`BUST_REGION_JA`: `SLPS_012.32` is detected like the other two (`bust_region_detect`). It counts as a 60 Hz, 240-line edition (`bust_region_is_ntsc`, NTSC-U's video timing and constants; `../decomp/japan.md` "Timing and display"), with one language (`bust_region_has_lang` 0 only); the LANGUAGE row is locked (dimmed) there.

### The edition record

What the Japanese edition does differently beside its addresses and clock is one `bust_edition` record an edition in `game/region.c` (`bust_edition_get`), read where the difference shows; no caller outside `region.[ch]` tests `BUST_REGION_JA`. Its fields: the art set (`art`, `bust_art_ja()`: the front end's and HUD's sheets and the code laying them out; the Japanese coordinates are `layout/ja.bdat`, `LAYOUT.md`), the EXE's per-language tables (`lang_tables`: the pause and MISS positions, the title's strings; `miss_x` 108 without them), the boot logos (4), the menu and select songs (`0x1c` / `0x1d`), Circle as the confirm default, the late move's arming (off), the credits' scroll divisor (2), the option screen's page 0 rows (3), the XA song table's length (`xa_songs` 32, 40 on the others: the extractor's read of `0x80059c40` into `music.bdat`) and the disc's file names for the English ones (`path_alias`: `PLAYER1/`, `STAGE/`, `DFS1/G_COMMON.DFS` ..., given to `format/lang.c`; the disc is read through them before any content exists, so they stay in the record). `tests/test_region.c` checks the three records. The tour (`scripts/auto/tour.lua`, shots every 15 frames of each screen) draws the same front-end frames on all three discs; its battle frames vary from run to run in any build (the round's start tick, the music clock).

### Paths, map and overlays

- **Paths:** the disc has no locale letters. `bust_lang_set_unlocalised` (set with the region) makes `bust_lang_path` map the English names (`PLAYER1E/`, `PLAYER3E/`, `STAGEE/`, `DFS1/G_COMM_E.DFS`, `JOCYUS_E.DFS`, `PRACTI_E.DFS`, `SELECT_E.BPE`) to the Japanese ones (`PLAYER1/`, `PLAYER3/`, `STAGE/`, `G_COMMON.DFS`, `JOCYUSEP.DFS`, `PRACTICE.DFS`, `SELECT.BPE`), and upper-cases the EXE's own lower-case paths (`stage\ST_FRIE.DFS`).
- **The map:** `region_map_ja.c`, generated like NTSC-U's: `python3 tools/editions/gen_region_map.py proprietary/re/ja/map proprietary/disc/pal/SCES_013.13 proprietary/disc/ja/SLPS_012.32 engine/src/game/region_map_ja.c ja 0x80098758`, from `exe_map.py`'s output in `proprietary/re/ja/map*` (copies in `decomp/map_ja/`). Most of the Japanese code changed, so the pairing is sparse (4900 short ranges). `decomp/map_ja/anchors.tsv` adds the tables and functions placed by hand, each with its basis, and wins over the pairing. `tools/editions/find_counterpart.py` proposes a candidate for a PAL address the map lacks (code: the paired function and the aligned instruction; data: a content search with the pointers masked; BSS: the paired globals around it).
- **Overlays:** the slot and stage overlays load at the Japanese bases (the EXE's table at `0x80010d24`: first slot `0x801d5888`, second `0x801d9340`, stage `0x801dcdf8`), the mode overlays at `0x80098758`. The second slot is the first's file moved up by the slot spacing (PAL `0x381c`, from `0x801de00c`; Japanese `0x3ab8`): `region.c` `bust_ra` maps an address in player 2's slot as its first-slot copy plus the edition's spacing, and `bust_ra_pal` the other way (`tests/test_region.c`). No engine code reads player 2's copy today; the dancer extractor reads player 1's.
- **Native pointers:** a pointer read from the edition's EXE that the inverse map lacks, or whose inverse does not map forward to it again (the sparse ranges overlap on the Japanese side), comes back from `bust_ra_pal` in the KSEG1 mirror (`0xa0000000 | offset`); `bust_ra` folds it back unchanged. This applies to NTSC-U too.
- **Overlays by name:** an extractor names the stage or dancer overlay it runs (`bust_region_set_stage` / `bust_region_set_slot`); an address in the stage or slot area then goes through that overlay's own map (`region_ovl_ja.c`, `tools/editions/gen_ovl_map.py`: each PAL overlay aligned with the Japanese one, code and data, pointers into the overlay masked; `decomp/map_ja/ovl_anchors.tsv` places by hand what the alignment misses, the mode overlays' too). The extractors read overlay bytes at `bust_ra(addr) - bust_ra(load)`, not `addr - load`, so the same code serves every edition.

### Content and screens

- **Extraction:** the content equals NTSC-U's for the stages (floors, lights, retargets, tables, palette cycles) and the dancers (node maps, rigs, hand swaps, shadows, blinks, attacks, companions), except where the Japanese disc differs (three charts, the file names).
- **What differs on purpose:** the Japanese option screen is other code; the content extracts its own pages (`extract_ui.c` `opt_edition`, `../decomp/japan.md` "The option screen"), so OPTIONS > SOUND opens its SOUND page. The main menu draws the Japanese band, header and rows (`../decomp/japan.md` "The main menu"); the menus' confirm button is Circle until chosen. The 1P select draws the Japanese sheet at its own geometry (`layout/ja.bdat`, `LAYOUT.md`); so does the versus select. The port's additions keep off the Japanese band (its words left, its logo right): a list's title is left-aligned at x 12 there, the help button sits under the band's right end, the 1P select's mode and costume icons under its right picture; the select's body has the noise behind it to the frame's edges (the original leaves black between its columns and under its 240 lines). The Dance View's labels are the EXE's own words at the Japanese places; the battle HUD's banners read their rectangles from the Japanese functions' immediates (`hud_art.c`); the pause and practice screens use their English defaults (the Japanese EXE has the same words, referenced from code). The credits read the Japanese ENDING's own 141 records.
- **The rules:** the same as NTSC-U's but for a rejected move, which the Japanese edition does not arm (`../decomp/japan.md` "The rules"; `game/scoring.c`). `score_tier_prev` is `0x8006eacc`.

## Spanish on the NTSC-U disc

PAL's Spanish files word for word, drawn with PAL's layout, so the PAL language checks cover it; there is no NTSC-specific look. It runs headless: `tools/formats/disc_image.py --lang all` unpacks every language's trees, `--lang 4` extracts language S's content, and `scripts/auto/tour.lua` passes on both discs (story, versus, practice and the options). Its text and art are PAL's Spanish (`../decomp/ntsc.md` "Spanish and the other languages").

Tests: `tests/test_region.c` covers the translation, the inverse, the overlays, the clock and the languages. With `BUST_NTSC_DISC=<tree>` it also checks the detection and the NTSC-U EXE's tables read through PAL addresses.
