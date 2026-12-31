# The front end: screens, mode flow and HUD art

Which mode follows which on which input, what each front-end screen writes, how the menus, the title, the credits and the battle HUD are drawn, and which texture sheets they sample. Sources: the mode overlays (`../decomp/overlays.md`, `../decomp/overlay_adver.md`, `../decomp/overlay_select.md`) and the EXE exits; decompile cross-checked with the stores. Reconstruction: `../../decomp/overlay_adver_flow.c`, `../../decomp/overlay_select_flow.c`. The engine's implementation of these screens is `../engine/MENUS.md`.

## How a screen is left

Every screen that changes overlay stores `mode_index = 0x1f` with `scene_next_mode` (`0x800693c8`) and `scene_overlay` (`0x800693cc`); mode 31 installs `BIN1\<overlay>.DBI` (index below) and jumps to `scene_next_mode`. Overlay index: 0 GAME, 1 VIEW, 2 SELECT, 3 SELECT2P, 4 ENDING, 5 ADVER. Pad bits (words at `0x800687e8 + 8*port`, `+0` held, `+2` rising edge): Up 0x1000, Right 0x2000, Down 0x4000, Left 0x8000, Start 0x800, Select 0x100, Cross 0x40, Triangle 0x10 (`../decomp/d_80029fb0.md`). "Confirm" below is Start or Cross (0x840).

## Mode graph

| from | on | to | via | notes |
|---|---|---|---|---|
| 0 boot | always | 29 -> 30 language menu | direct | `mode_index = 0x1d` |
| 30 language menu (NTSC-U: ENGLISH / ESPAN{OL only) | confirm, or 0x5dc ticks of `0x80097a40` without one (the cursor's language is taken, `0x80038180..0x800381c0`) | 1 | 31 {1, ADVER} | `0x80037e1c`: next 1, overlay 5, exit `0x80038364..0x80038384`; language byte `0x80061498` is set here (`0x800382f4`, `0x80056e14[cursor]`, its only store) |
| 1 logos (2) | five logos x ~150 ticks, or Start | 3 | direct | mode 2 shows 5 logo pairs; Start jumps to substate 5 |
| 3 movie open | always | 4 | direct | `\STR\OPENING.STR;1`, 0x259 frames |
| 4 movie | end, or Start/Cross on either port | 5 | direct | `skip_present` is 1 while the movie owns the display |
| 5 title init | always | 6 | direct | loads `dfs1\title.dfs` |
| 6 title | Start (either port) | 9 | direct | sfx 0x24 |
| 6 title | 0x5dc ticks idle | 7 (demo battle) | 31 {7, GAME} | |
| 8 demo (mode 7/8) | 30 s (`music_clock >= 0x5dc`) | 1 | 31 {1, ADVER} | `scene_arg_a = 1`; back to the logos (NTSC-U: 0x708 ticks, `scene_arg_a = 3`, the opening movie; `../decomp/ntsc.md`) |
| 8 demo | any pad edge | 5 | 31 {5, ADVER} | straight to the title |
| 9 main menu init | always | 10 | direct | cursor 0, `moveset_index = {0, 2}`, `stage_id = 0` |
| 10 main menu | item 0 | 11 | 31 {11, SELECT}, `scene_kind = 1` | 1P ladder |
| 10 | item 1 | 15 | 31 {15, SELECT2P}, `scene_kind = 2` | versus; drawn dimmed and skipped by the cursor unless both ports hold a digital pad |
| 10 | item 2 | 11 | 31 {11, SELECT}, `scene_kind = 3` | practice |
| 10 | item 3 | 19 | direct | option screen, ADVER stays resident |
| 10 | item 4 | 11 | 31 {11, SELECT}, `scene_kind = 4` | dance view; drawn dimmed and skipped by the cursor until some dancer is cleared |
| 10 | idle voice ends with no input | 5 | 31 {5, ADVER} | `adver_menu_timeout_flag` |
| 12 1P select | confirm on a free slot, `scene_kind` 1 | 13 | 31 {13, GAME} | |
| 12 | `scene_kind` 3 | 21 | 31 {21, GAME} | practice |
| 12 | `scene_kind` 4 | 23 | 31 {23, VIEW} | dance view (mode 23 is the EXE half, the VIEW overlay supplies its hooks) |
| 12 | Start+Select (either held) | 9 | 31 {9, ADVER} | |
| 12 | idle voice ends | 5 | 31 {5, ADVER} | the title |
| 16 versus select | both players ready | 17 | 31 {17, GAME} | `scene_kind` 2; 3 -> 21, 4 -> 23 {VIEW}, otherwise 13 (unreachable from the menu) |
| 16 | Start+Select | 9 | 31 {9, ADVER} | |
| 16 | idle voice ends | 5 | 31 {5, ADVER} | the title (as 12) |
| 14 battle ladder | lost, or quit | 5 | 31 {5, ADVER} | `mode13_exit`, `scene_exit_kind 5, arg 5` |
| 14 | all 12 opponents beaten | 27 | 31 {27, ADVER} | after `mode_record_clear` (kind 0x1b) |
| 18 versus battle | end, pause QUIT | 15 | 31 {15, SELECT2P} | `0x80025920` after the WINS / DRAW banner, no result screen; the pause QUIT `(3, 0xf)` too |
| 22 practice | exit | 5 | 31 {5, ADVER} | `0x800328d8` / `0x800340f8`; the title |
| 24 dance view | exit | 5 | 31 {5, ADVER} | `0x8003c3a8`; the title |
| 27 ending movie | dancer id < 11 | 28 | direct | `\STR\<NAME>_END.STR;1` per dancer; id >= 11 skips to 25 |
| 28 | movie end, or Start of the active player | 25 | 31 {25, ENDING} | |
| 26 credits | song 0xf ended (`xa_channel == -1`) or the active player's Start (`0x8009e158..0x8009e1bc`) | 5 | 31 {5, ADVER} | |
| 20 option | exit row / Start+Select | 9 | direct | page 4 (below) |

## Globals written by the screens (EXE addresses)

| address | name | written by | value |
|---|---|---|---|
| `0x800615b8` | `scene_kind` (u16) | main menu | 1 ladder, 2 versus, 3 practice, 4 dance view |
| `0x800693c8` / `0x800693cc` | `scene_next_mode` / `scene_overlay` | every exit | see the table above |
| `0x80068782` | `active_player` (s8) | main menu | 0 or 1: the port whose Start/Cross edge confirmed the item (port 0 wins a tie: port 0's edge is tested first, `0x8009e558..0x8009e578`) |
| `0x80068770` / `0x80068774` | `moveset_index[0..1]` (s32) | main menu init ({0, 2}); 1P select; versus select | dancer id 0..13 |
| `0x80068752` | `stage_id` (s16) | main menu init (0); versus select | stage id 0..11 |
| `0x80068754` / `0x80068755` | `alt_costume[0..1]` | selects | 1 = costume B (see below) |
| `0x80068762` | `difficulty` (s8) | option GAME page | 0 EASY, 1 NORMAL, 2 HARD |
| `0x80068768` | `hud_prompts_on` | option GAME page | ON/OFF of the prompt rows (nonzero = ON is inferred) |
| `0x800615d4` | `alt_song_flag` | option SOUND page | 0 / 1: VOCAL / INSTRUMENTAL music (adds 0x10 to the XA channel) |
| `0x800615cc` | `mono_mode` | option SOUND page | 0 stereo, 1 mono |
| `0x80097a9a` | `cd_volume` | option SOUND page | 0..0x7f step 4, default 0x7f |
| `0x80077658` | `master_scale` (s16) | option SOUND page | 0..0x1000 step 0x80, default 0x1000 |

The memory-card save record carries all six option values (`d_80029fb0_card.c`): `alt_song_flag`, `mono_mode`, `cd_volume`, `master_scale`, `difficulty`, `hud_prompts_on` (`card_load_ui` restores them from the payload, `0x8002bd40..0x8002bd94`, then applies the volume and the mono mode). At boot, set by code and not by EXE data, `difficulty` is NORMAL (1) and the prompts are on (`0x8001dd10`, `0x8001dd18`), `cd_volume` is 0x7f (`0x8003c840`), `master_scale` is 0x1000 (`0x80034ae0`), and `mode0_boot` zeroes `mono_mode` and `alt_song_flag`.

## Main menu (modes 9/10)

State `adver_menu_state` 0 intro animation, 1 idle, 2 leaving. In state 1 sub-state 0 moves the cursor (Up/Down, hold-repeat after 20 ticks then every 10, sfx 0x101) and, on a Start/Cross edge on either port, sets `active_player`, plays sfx 0x100 and goes to sub-state 1, which waits for that sound's voice to end (`0x8009e5cc`); the leave states free the sfx bank and, once `xa_channel == -1`, run the dispatch table above. If the idle XA voice finishes with no input the menu times out to the title.

All five rows are always drawn; an unavailable one (versus without two digital pads, the Dance View before a clear) is drawn at brightness 48 instead of 128, and the cursor skips it. The Dance View row is available when `sum(record_cleared[0..13]) != 0`. The art of the menu is `DFS1\MODESEL.DFS`; the item labels are not in the overlay code. The rows are, in order, the 1P ladder, versus, practice, option and dance view (labels in "The main menu's art").

## Character select rules (SELECT, modes 11/12)

- List of 14 slots, Up/Down only, wraps mod 14; slot -> dancer id `[0,2,1,3,4,5,8,6,9,7,10,11,12,13]` (table `SELECT@0x800a5628`).
- Slots 0..9 are always available. Slots 10..13 (dancers 10, 11, 12, 13) are skipped by the cursor unless unlocked: `mask = 0x3ff | record_flag_a<<10 | record_flag_b<<11 | record_unlock_5<<12 | record_unlock_3<<13` (bytes `0x80051c14..17`; `mode_record_clear` sets them: first/second clear above difficulty 0, then clearing as dancer 5 / 3; `b_8001be08.md`).
- Confirm = Start/Cross on a slot whose bit is set in the confirm mask (= the mask above, except `scene_kind` 4 where it is the dancers with `record_cleared[id] != 0`). Select held (held or rising) when confirming sets `alt_costume[active_player] = 1` (costume B); the store is in `0x8009e738`.
- Engine: in the Dance View's select (`scene_kind` 4) a dancer not cleared yet has its list name at half brightness (`frontend_draw.c`, shade `0x40`). This is an engine choice, not read from the disc.
- Only the active player picks in this screen (the other port's choice is `moveset_index[1]`, left at its menu value 2 for the ladder, where the opponents come from the chart). The 1P ladder picks no stage (the chart does).
- Start+Select cancels to the main menu; the idle voice ending returns to the title.

## Versus select (SELECT2P, modes 15/16)

- One screen for both dancers and the stage: a 2 x 7 grid, cells `row0 10,0,2,1,3,4,11 / row1 12,5,8,6,9,7,13` (`SELECT2P@0x800a3304`); stage list `[0,2,1,3,4,5,8,6,9,7,10,11]`.
- Each port moves its own cursor: Left/Right step +-1 within the row of 7 (wrapping at its ends, `0x800a284c` / `0x800a28e0`) and pass over locked cells, Up/Down +-7 (mod 14), a locked target leaves the cursor in place (the engine's port is `vs_move` in `src/game/frontend.c`); Start/Cross advances that port's phase 0 -> 1 (-> 2 when the other port is already locked), Triangle steps back. Dancer cells lock as in the 1P select (`0x800a34ee = record_flag_a | 0x1f3e | record_flag_b<<6 | record_unlock_5<<7 | record_unlock_3<<13`, bit n = grid cell n); stage cell 10 needs `record_flag_a`; cell 11 (stage 11) is never offered (`0x800a34f0 = 0x3ff | record_flag_a<<10` has no bit 11, the stage cursor skips cells whose bit is clear and the confirm tests the bit; the engine's `data/stages/robo.bdat` has `versus = 0`). The second port to lock the same dancer gets the other costume than the first's (Select at its lock is overridden, `0x800a237c..0x800a2490`). Inferred: the phase roles.
- On exit `moveset_index[0..1]` and `stage_id` are written from the cursors and the next mode follows `scene_kind`.
- The initial cursors are the previous values (`moveset_index`, `stage_id`), so after a versus battle (mode 18 exit -> mode 15) the screen reopens on the last pick.
- The art is drawn from `DFS1/ST_SEL.BPE` with the layout read from the real game's RAM (14 portrait cells with player frames, the stage picture, the name columns, the tags): `decomp/overlay_select.md` "SELECT2P on the real game". The stage is picked by the port that locked its dancer first, before or after the other port's lock (`0x800a2360..0x800a2370`, `0x800a2494..0x800a24f4`).

## Option screen (modes 19/20)

The original's option rows and save system are summarised in `Options.md`. There are five pages (`adver_option_pages` `0x800aec94`): 0 menu, 1 SOUND, 2 GAME, 3 MEMORY CARD, 4 exit. Page 0 has four rows; Start/Cross enters page = row + 1 (row 3 = exit, with an XA fade `xa_fade_out(0x1e)`); Start+Select from anywhere returns. The values are edited in copies at `0x801a4538..0x801a4552`; on the SOUND page `mono_mode`, `cd_volume` and `master_scale` follow the edited values live (the page's draw writes them every frame, `0x800a579c`, `0x800a61ec..0x800a61f8` unless the test-music fade flag `0x801a4559` is set, `0x800a6720..0x800a6728`; DEFAULT writes the four SOUND globals directly, `0x800a83f0..0x800a8448`), and `alt_song_flag`, `difficulty` and `hud_prompts_on` are copied to the live globals when the page is left through OK or Start+Select; the live globals are re-read into the copies each time a page is entered.

| page | rows | values |
|---|---|---|
| 1 SOUND | 0 music (2: VOCAL / INSTRUMENTAL) -> `alt_song_flag`; 1 output (2: STEREO / MONO) -> `mono_mode`; 2 volume bar -> `cd_volume`; 3 test music (12 XA channels `adver_test_music_xa`, plus 0x10 for the INSTRUMENTAL variant); 4 master volume -> `master_scale`; 5 test sfx (0x25); 6 DEFAULT; 7 OK | Left/Right; defaults: alt_song 0, mono 0, `cd_volume` 0x7f, `master_scale` 0x1000. `cd_volume` is applied live (`0x8003cb14`), `mono_mode` is applied live every frame (calls `0x80043ef0` when 1, else `0x80043f00`; their SPU roles are inferred) |
| 2 GAME | 0 difficulty (EASY / NORMAL / HARD, 3 values) -> `difficulty`; 1 prompts (2) -> `hud_prompts_on`; 2 OK | |
| 3 MEMORY CARD | 0 SAVE (`card_save_ui` `0x8002c1f8`), 1 LOAD (`card_load_ui` `0x8002ba80`), 2 back | the card code is in the EXE |
| 4 exit | waits for the leaving voice, frees the sfx bank, mode 9 | |

There is no DISPLAY / LANGUAGE page: the language is chosen once at boot (mode 29/30) and the screen has no zoom or camera rows. The strings that name the rows are EXE language tables at `0x80055480` (ids in `Options.md`), indexed by `language`.

### The option pages' packets

Read from the emulator with `tools/overlay/option_layout.py`. `state(page, cursor, ...)` runs the page handler (`0x800a3898` page 0, `0x800a5618` SOUND, `0x800a877c` GAME, `0x800a9ef0` MEMORY CARD) with the page word `0x801a4508` set.

The option overlay's material table is 13 records at `0x800ae7fc` (not the main menu's `0x800ae314`); material k is `OPTION.DFS` entry k + 1:

| k | entry | file | content |
|---|---|---|---|
| 0 | 1 | `Titlebar.tim` | 128 x 82; the header band pieces |
| 1, 2 | 2, 3 | `noise0/1.TIM` | the noise |
| 3..7 | 4..8 | `Font.tim` | 256 x 232, 11 palette rows: the label sheets of the five languages, English = entry 4 |
| 8..12 | 9..13 | `Option.tim` | 256 x 256, 16 palette rows: the bars, the slider and the labels; English = entry 9 by the language order (inferred); the pages also use k = 9, so the copies may be per-layer |

On the real game's VRAM (GAME page; `tools/trace/select_intro_probe.lua PROBE_MODE=10 PROBE_VRAM=1`) the five `Option.tim` entries are all loaded, each byte-identical to its disc copy, at VRAM x 512 / 576 / 640 / 704 / 768, y 256 (their CLUTs at x 672, y 217 / 201 / 185 / 169 / 153). Material 9 (the plates: the GAME header, the SOUND page's TEST plates) is therefore entry 10. The GAME page's difficulty bars are the real packets' own 190-wide windows of the 240-wide bar art (`SPRT` at (33, 93) / (161, 113) / (289, 93), u 0, v 240, w 190): their ends are the original's.

A sprite's CLUT word is `descriptor.clut + (row << 6)`, and a sprite's texture page and its CLUT come from different materials. Each `SPRT` follows its own `DR_MODE` whose tpage is a descriptor's `+0x16` (`lhu a3, 0x196(t2)` = material 8, `0x1f6(t2)` = material 10 in `0x800a877c`; Ghidra shows a literal 0), while its CLUT word is the descriptor's of another material (captured from the page handlers' `SetDrawMode` calls `0x8004fd40` in `extract/extract_ui.c`, and the TIMs' texels). The plate strips (v 240..255) differ per copy: entry 9 one 240-wide plate, entry 10 a 132-wide plate (u 0..131) and the 76-wide tag (u 136..211), entry 11 a 190-wide plate, entry 12 a 158-wide one; entries 11..13 have an empty CLUT row 14. Per plate (texels entry / palette entry): SOUND's TEST plates 10 / 9 (the short plate, the dark ramp), the BGM / SE tags 10 / 10, EXIT and GAME's header plates 9 / 10 (the whole plate, entry 10's lighter ramp), GAME's difficulty plates 11 / 9, the rest 9 / 9.

The test-music row's PLAY icon is a `SPRT` from the label sheet (`Font.tim`, v 168, 18 x 13: the Cross u 0, the Triangle u 24, the Square u 48, the Circle u 72; STOP's is the Triangle at (326, 170)).

The ordering table is LIFO within a slot: the creation-order list must be drawn reversed (in creation order the label bars hide their own text).

The row values (VOCAL / INSTRUMENTAL, STEREO / MONO, EASY / NORMAL / HARD, the test-music number) and the row names are drawn with the EXE text system (`text_put_string`, stubbed in the harness), so they are not in the packets. The sprites are the bars, the 76 x 16 label plates, the slider and the header band:

- The slider (`vol` / `scale`): the thumb's x and a yellow / red LINE_F2 pair end at `319 + volume` and `319 + scale / 32`. On the real SOUND page's VRAM at the defaults: yellow rows 103..104, x 319..445, red rows 139..140, x 319..446, the thumb 4 px wide at x 446, rows 101..107, all in front of the track.
- SOUND page cursors 0..7 change the highlighted bar's palette row (968 / 1160 = rows 11 / 14 of material 8); the test-music row draws one extra sprite from the number.
- Page 0: 3 rows at y 77 / 122 / 167. The packets show the selected row at palette row 2, else 3, of material 3; the handler computes the row's CLUT as `7 - selected` (`0x800a3ad4`). The two are not reconciled here.
- GAME: 16 packets. The memory-card page: the title only (the slot UI is the EXE's).

### The option screen: entry, tracks and test rows

The way in (a pcsx-redux trace, `select_intro_probe.lua PROBE_MODE=10 PROBE_TAPS="110:6,120:6,130:3"`): the menu's option item runs the menu's whole leave (confirm at frame 131, mode 19 at 262: the same 132 ticks as the other items); mode 19 (`0x800a339c`, the init and the load of the option data) lasts 104 frames with nothing animated (only `0x801a4556` changes); mode 20's page 0 is drawn whole and static from its first frame (only the frame counter `0x801a450e` runs). The option screen has no intro animation.

The pages' contents (from the disassembly, the emulator and the page handlers):

- The texts' font 2 comes from the mode-20 update `0x800a3570`, which stores it at `0x800a36a0` in the delay slot of its call to the page's handler (table `0x800aec94`: `0x800a3898`, `0x800a5618`, `0x800a877c`, `0x800a9ef0`).
- Every discrete state is a packet list: page 0 by cursor, SOUND by cursor x alt song x mono, GAME by cursor x difficulty x prompts. The 12 test-music labels are the page's material-520 sprites: one per track, two for track 5, and track 11's is 14 px high at y 114.
- The row names come from the EXE text calls (palette 6 = the current / selected value, 7 = the others).
- TEST plays `adver_test_music_xa[n]` (`0x800aec64`, 12 words { 0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11 }) + (`alt_song` << 4) through `0x8003c8d4` (`0x800a3640..0x800a3668`): the labels are not in channel order.
- SE TEST (`0x800a8364..0x800a83b0`): Start (without Select) or Cross (`0x800a8210`, mask `0x840`) stops the previous handle (`0x800352b8` on `0x801a450c`) and stores `sfx_play(SfxEntry[adver_test_sfx].cue, -1, -1, -1)` (`0x80087668 + 12 n + 4`); the resident bank holds entries 0..0x25 with cue = index (the battle RAM), so value `n` (0..0x24, the row's count 0x25) plays cue `n`. The page prints the value's name (`char *[0x25]` at `0x800aed10`, font 3, palette 0, on every cursor row; the static states leave font 3 out) centred on x 361, y 152. On the real SOUND page (a pcsx-redux GPU dump at the option screen poked as mode 19) the first name's glyphs start at x 321, half its 79-unit advance left of the row's 361. The PAL SOUND page against the engine's (`tools/overlay/fe_compare.py --dy 0`) differs only in the header's OPTION, which the engine draws as its plural OPTIONS, and the EXIT row, which the engine's bar replaces with BACK.
- DEFAULT = VOCAL, STEREO, 0x7f, 0x1000; the prompts row is ON left, OFF right.
- Page 0's rows, top to bottom: SOUND (y 77, cursor 0), GAME (122, cursor 1), MEMORY CARD (167, cursor 2), then EXIT; Start / Cross sets page = cursor + 1 (`0x800a4ea8`-`0x800a4eb4`). A row's texels come from material `8 + language` (English and German; `3 + language` for the others: `0x800a39dc`-`0x800a3a20`, the window tables `0x800aebdc` / `0x800aebac`) and only its CLUT from material 3 (`0x800a3ad4`, row `7 - selected`). OCR of `OPTION.DFS` entry 9 at the rows' windows reads SOUND at (0, 52) and MEMORY CARD at (0, 35). On the real game (pcsx-redux, `select_intro_probe.lua PROBE_MODE=10 PROBE_TAPS="110:6,120:6,130:3,420:14"`) Cross at page 0's initial cursor 0 sets the page word `0x801a4508` to 1, whose handler `0x800a5618` draws the SOUND header.
- The title words of the option pages' header are label-sheet windows: see "The menu label sheets' lettering".

## The title on the real game

The title art is `DFS1\TITLE.DFS` entries 0 and 1 (two 256x256 8bpp halves, read from the decoded picture). Not known: the halves' screen positions. `MODESEL.DFS` entry 1 is the 128x82 panel tile of the header band (the shutter texture).

Measured from pcsx-redux dumps of the first 80 frames (`select_intro_probe.lua PROBE_MODE=6`; disasm of `0x800ad0f0`):

- The fade `0x801a45a6 += 0x20 dt` to 0x400 (frames 1..32; `0x801a45a8` = 1 when done). The brightness of the two halves and of the copyright strip is `sin(fade) >> 5` (109 at frame 21, fade 672), not linear.
- The copyright strip is `TITLE.DFS` entry 2 (4bpp, 168 x 16, its palette row (512, 2)) drawn as three sprites at y 233: `(114, uv (0, 0), 16 x 9)`, `(130, uv (16, 0), 151 x 8)`, `(281, uv (16, 8), 116 x 8)`.
- Once the fade is done the counter `0x801a45a0 += dt` and at 0x1a flips `0x801a45a2`, which starts at 1: the text is shown from the fade's end (frame 33), hidden from 58, shown from 84, and so on.
- The text is the EXE's string `0x80055810[language]` ("PUSH START BUTTON", not "PUSH START") in text font 2, palette 6, x = 0x100 - width / 2, y 0xa0.

## The pause menu

From `pause_menu` `0x80025af4`. The window `(x1 - 8, 0x4e, width + 0x10, 0x32)` is a tile of colour `0xc4c4c4` in semi-transparent mode 2 (subtractive: it darkens the scene), the choice bar `(x1 - 4, choice * 0x14 + 0x55, width + 8, 0xf)` is blue and semi-transparent with ABR 0 (mode byte 0, `0.5 * back + 0.5 * front`; `tile_draw` `0x800377f8` treats any mode but 0xff as semi-transparent with ABR = mode, `0x80037898..0x800378b4`; the engine's port is in `src/app/frontend_draw.c`; the Dance View dialog uses the same bar, `0x8003c544..0x8003c5a8`), and RETRY / QUIT are text-system rows 0 / 1 at `(x1, 0x58)` / `(x2, 0x6c)` in font 2, palette 0. `pause_check` / `pause_menu` (`decomp/c_80022958_turn.c`): START during a round opens it, cue 0x23, the battle clock and the music stop; Up sets RETRY (0) and Down sets QUIT (1) (cue 0x1f on a change); START or Cross confirms after 30 frames. Layout from the EXE's English column: line x `0x80054de0[0]` = 0xce, second line x `0x80054dec[0]` = 0xd8, window width - 0x10 `0x80054df8[0]` = 0x64, strings `RETRY` (`0x800555d4`) and the quit string (`0x800555ac`).

## Movies and logos

- The ending movie: a cleared ladder plays the active dancer's `STR/<NAME>_END.STR` (table `0x800ae2bc`: ids 0..10 = HEAT STRI FRIE HAM KELY SOTY PINK KITY HIRO GAS CAPO; 11..13 have none); mode 28 lets the active player's Start skip it; the credits (modes 25/26, `ENDING.BPE`) follow, then the title.
- The opening movie (`STR/OPENING.STR`, 0x259 frames, modes 3/4) plays before the title, skippable by Start or Cross.
- The five publisher logos before it (`M_LOGO.BPE`, modes 1/2; read from the decoded pictures): the pairs are (entry 0, 1) the publisher's card, then (2, 3) .. (8, 9) four company logos, each a left and a right 256 x 256 4bpp half at x 0 and 0x100. Per logo 50 ticks of fade in, 1, 50 held, 50 of fade out (151 ticks; `adver_logo_step` `0x800a2de0`); Start skips all. The fades are a full-screen subtractive tile over the halves at colour 128 (`decomp/overlay_adver.md`); the engine draws the same (`game/logos.c` `bust_logos_fade`, `frontend_draw.c` `bust_fe_draw_logo`; `tests/test_logos.c`, `test_bpe.c`).

## The Dance View (modes 23/24)

The select's `scene_kind` 4 loads the dancer on its own stage (12 and 13 use the stage and models of 5 and 3, as `VIEW.DBI`'s init hook does) with the stage's song, shows only that dancer, and runs the VIEW overlay's per-frame hook (`0x8009d348`, `.claude/docs/decomp/overlay_view.md` "The ported menu"): a 15-step route of moves from the 66-entry menu, a preset, a speed, a camera row and the free orbit camera. Start opens the EXE's CANCEL / QUIT dialog of `view_mode_update`: lines at x `0x80059c08` / `0x80059c14`, width `0x80059c20`, the battle pause menu's window and bar; while it is up the VIEW overlay reads no input (it tests `0x80097a8a` at four places: `0x8009d81c`, `0x8009dfc4`, `0x8009e2a4`, `0x8009e450`) and the dance goes on; CANCEL closes it with cue 0x24, QUIT leaves.

## The main menu's art

From the overlay's draw functions run in the emulator (`tools/overlay/adver_menu_layout.py`). `ADVER.DBI` `0x8009efcc` (idle draw) calls `0x8009f1f8` (header) and `0x8009f8a4` (the five rows by the jump table at `0x8009cdf0`). Run on the idle state (the intro `0x8009de44` reaches state 1 after 39 steps from the init values `0x801a44c8 = 0x200`, `+2 = -8`, `+6 = -0x18`), with the English language byte (`0x80061498 = 0`), it emits, in the 512-wide console frame:

- The header band at y -8: four 128 x 41 pieces of the panel (`MODESEL.DFS` entry 1: top half at x 0 and 384, bottom half at 128 and 256, the last two mirrored).
- Two header labels from the label sheet (`MODESEL.DFS` entry 4, 256 x 232, palette row 1): `(128, 36, 112 x 18)` at (137, 6) and `(124, 0, 122 x 18)` at (253, 6) ("MODE SELECT").
- Five rows at y = 64 + 36 * i, each 17 high, palette row 6 when selected else row 7 (windows `{x; u, v, w}`): row 0 `{147; 208, 72, 14}` + `{161; 0, 72, 204}` ("1" + "PLAYER GAME"), row 1 `{143; 224, 72, 22}` + `{165; 0, 72, 204}`, row 2 `{188; 0, 89, 136}`, row 3 `{187; 0, 184, 137}`, row 4 `{167; 0, 106, 178}`. Row i matches the dispatch table's items; the labels read 1PLAYER GAME, 2PLAYER GAME, PRACTICE, OPTIONS, DANCE VIEW.
- The selection frame: four 1-px gold (`255, 214, 0`) vertical line pairs, x = left - 10 (and -1) and right + 10 (and +1), from row y - 5 for 27 px (rows y - 5 .. y + 22). Inside the verticals are two boxes, each a pair of `LineF3` polylines (top + right, left + bottom), for row 0 `(138, 59)..(374, 86)` and `(139, 60)..(373, 85)` (read from the real menu's RAM). The frame is drawn with the rows (from the intro's sub-state 2), not only when idle.

The materials: k = 0 is the panel (entry 1), k = 3 the sheet (entry 4). `0x8009eff4` is not a tile: it is the full-screen noise (`MODESEL.DFS` entries 2 / 3, as the selects' noise; material `((0x801a44ea & 2) != 0) + 1`, so the palette changes every two frames; colour 128, random uv through the 128 x 128 texture window), drawn under everything. The other languages' sheets (entries 5..8) have their own rectangles.

## The main menu on the real game

Measured from pcsx-redux dumps of its first 100 frames (`tools/trace/select_intro_probe.lua PROBE_MODE=10`, run through `tools/overlay/select_frame.py --ovl ADVER --entry 0x8009d96c`; formulas from the disasm).

The per-frame update `0x8009d96c`: the frame counter `0x801a44ea` (0..3), then `0x800ae4c8[state]` (`0x8009de44` intro, `0x8009e494` idle, `0x8009e66c` leaving). dt is the s16 `0x801a44de`. The intro's sub-states (`0x800ae4d4`), from the init's `0x801a44c8 = 0x200`, `44ca = -8`, `44ce = -0x18`, amplitude `44e6 = 0x10`:

| sub | function | update | draws | frames |
|---|---|---|---|---|
| 0 | `0x8009de84` | `44f0 += 0x20 dt` to 0x400 | the noise at sin(44f0) >> 5 | 1..32 |
| 1 | `0x8009e0e8` | `44d8 += 0x30 dt` (to 0x400); `44c8 = (44c8 * 4096 - sin(44d8) * 0x30 dt) >> 12` until <= 0 | header, noise | 33..50 |
| 2 | `0x8009e1b0` | `44d8 += 0x30 dt`; `44ce = (44ce * 4096 + sin(44d8) * 0x30 dt) >> 12` until >= 208 | header, rows, noise | 51..62 |
| 3 | `0x8009e290` | `44e2 += dt << 10`, `44d8 += dt << 10` (at 0x1000: 0, direction `44e0 = (rand() >> 13) * 0x400 + 0x200`); shake `44d0 / d2 = (sin(44d8) * (8 - ((s16)44e2 >> 12)) * sin / cos(44e0)) >> 24`; `44e4 += dt << 9` (at 0x800: 0, `44e6 -= 4`; at 0 the idle state); sway `44d4 = (u32)(sin(44e4) * 44e6) >> 11`, `44d6 = sin(44e4) * 44e6 >> 12` | header, rows, noise | 63..77; idle from 78 |

What follows which word (`select_offsets.py --menu`): the header (`0x8009f1f8`) `44c8` / `44ca` + shake + sway x; the rows and the selection frame (`0x8009f8a4`) y = `44ce` - 144 + 36 i + shake y + sway y, x + shake x. Sounds: the menu's bank (`MODESEL.DFS` entry 0) is byte-identical to the selects' (cues 0x100 confirm, 0x101 move, 0x102, 0x103).

The confirm and the leave (from the disasm, every frame 118..236 dumped, and the next mode's frame). The idle state `0x8009e494`: sub-state 0 runs the cursor `0x8009da64` while the song plays and `0x8009e52c` (a Start / Cross edge on either port: `active_player`, sound 0x100, its voice handle in `0x801a44e8`, sub-state 1); when the song has ended it sets `0x801a44f7` = 1 (the time-out) and sub-state 1. Sub-state 1 `0x8009e5cc`: after a confirm it waits for the sound's voice to be free (49 ticks in the trace: the sample is 47), then `xa_music_fade_start(0x50)` and the leaving state; after the time-out it starts the fade and goes to the leaving state's sub-state 3 at once (no animation, then the title). The leaving state (`0x8009e66c`):

| sub | update | draws | frames |
|---|---|---|---|
| 0 (`0x8009e6ac`) | `44d8 += 0x18 dt` (to 0x400); `44ce = (44ce * 4096 - sin(44d8) * 0x30 dt) >> 12` until < -29 (then -30) | header, rows, noise | 171..185 |
| 1 | `44d8 += 0x30 dt`; `44c8 = (44c8 * 4096 - sin(44d8) * 0x30 dt) >> 12` until <= -512 | header, noise | 186..203 |
| 2 | `44f0` from 0x400 += 0x60 dt to 0x800: the noise (0, (256 - h) >> 1, 512 x h), h = (0xef sin >> 12) + 1, colour 0x80 + (sin(a - 0x400) * 0x7f >> 12); then (`44f2` = 1) += 0x70 dt to 0x800: ((512 - w) >> 1, 127, w x 1), w = (0x1ff sin >> 12) + 1, colour 255 | the tube | 204..214, 215..224 |
| 3 / 4 / 5 | 3 (`0x8009ee14`) frees the sfx bank and goes to 4 (5 after the time-out); 4 (`0x8009ee7c`) waits for `xa_channel == -1` and dispatches; 5 (`0x8009efa4`) leaves to the title | nothing | 225..; mode 31 at 252 (82 ticks after the fade began, as in the selects) |

## What `scene_kind` changes after the select

Read from every access to `0x800615b8` in the EXE (r2 scan, and the decomp of each site). The mode handlers 13 / 14 (ladder), 17 / 18 (versus), 21 / 22 (practice) and 23 / 24 (Dance View) never read `scene_kind`: the EXE has 17 accesses, two writes (`0x8001d158` `mode7_init` and `0x8001dd20` the boot: 0 = the attract demo) and 15 reads, all in the loader, the camera and the dancer controller. So a mode behaves differently per kind only through these:

| site | function | kind 0 (demo) | 1 (ladder) | 2 (versus) | 3 (practice) | 4 (Dance View) |
|---|---|---|---|---|---|---|
| `0x8003a8ec` | `scene_start` `0x8003a8ac`: `CharStruct + 5` (the CPU flag, `mechanics/Placement.md`) | both dancers | the slot opposite `active_player` | neither | as 1 | as 1 |
| `0x8003adfc` | `view_assets_load` `0x8003add0` | | | | the PRACTI sound bank | the view TIM table and placement rectangles |
| `0x8003b4c8`, `0x8003b5b0`, `0x8003c154` | `loading_screen_step` `0x8003af7c` (`decomp/f_8003586c.md`) | the loading page | the page with `STAGE` + the round name (`chart_cursor`) | the page | no page; `PRACTI_<l>.DFS` pre-load, no announcer wait | no page; `DAN_VIEW.DFS`, no announcer wait |
| `0x800186dc`, `0x8001894c`, `0x800189f8`, `0x80019894` | the camera director (`decomp/a_800156c4_camera.c`) | the battle camera | | | 3 / 4: a fixed side view per `active_player` (eye `(∓0x754, 0x5d7, -0x1a5)`), no follow start, no turn cuts; on stage 11 ROBO without an opponent counts as special | |
| `0x80030348` | `dancer_cmd`: ids `0xa0` / `0xa1` invalidate the pose (and move SYOW's pet) | yes | yes | yes | no | no |
| `0x800305c8`, `0x80030a3c` | `dancer_ctrl_setup` placement | | | | | x 0 (±0x100 for dancer 10) |
| `0x80031bc8`, `0x80031d30`, `0x80031dc0` | `dancer_ctrl_tick` clip events | | | | 3 / 4: no `char_event_b` | voices play under `PF_HOLD_CLIP`; dancer 13 skips cue `0x1d03` |

Kinds 1 and 2 differ only in the CPU flag and the loading page's words; everything else that separates the ladder from versus is the mode pair (13 / 14 against 17 / 18, `decomp/b_8001be08.md`).

## Practice (modes 21/22)

Menu item 2 -> select (kind 3) -> mode 21 / 22 (`mode22_init`, `decomp/e_8002f628_practice_mode.c`): the dancer alone on its stage (12 and 13 use stages 5 and 3), the stage's song, the round intro, no opponent. The level select shows `PRACTICE`, `SELECT START LEVEL` and the level 1..7 with arrows; Left/Right change it (cue 0x1f), Cross confirms (cue 0x24).

- The turn rules are `turn_beat_handler` (`0x80032fdc`): each confirm beat clears the turn's score, counts `turns_played`, a finished special with combo > 6 and level <= the move's level raises the level (cue `u16[0x80054fac + level*2]` on slot 0x17, cue 0x20, banner timer 0x3c) and counts a finish combo; the turn's score is added to `total_score` and a scored turn to `hits_scored`.
- Practice has its own matching (`decomp/e_8002f628_practice_mode.c`): only PF_RESET / PF_SCORED are cleared a tick (no chart-code combo reset), the level is never set from the gauge, the move is matched against the move set's free list (`0x80056cf4`) in every section, a miss resets, then `score_move_result`; no steal, wind-up or gauge.
- The level select runs over the play (`mode22_run`): phases 0 / 1 run the stage, the camera and the render with `practice_level_select` drawn; Cross only sets `practice_done`; the level shown is the PlayerState's, so the turns (phase 2, from the first beat) start with it whether or not it was confirmed.
- The prompt (`hud_status`): one row for the active player only: the record of the last move's row (`0x80056760 + 8 row`), the one before once the level reaches the row's level (not past move 0x15), the fixed prompt with no last move; nothing under the level select. `hud_status` is gated only by the prompts option `hud_prompts_on` (`0x80068768`), not by the battle's countdown / wind-up tests of `hud_frame` (disasm `0x80033348`, `mode22_run`), so the row never blinks at the chart's turn changes; and none of `hud_status` / `beat_bar_hud` / the turns run before phase 2, so after Cross (`practice_done`) only the round intro's banners show until the first beat.
- The result screen (`result_screen`, `0x800340f8`) shows RESULT, DANCE SCORE = total, DANCE RATE = hits*100/turns, FINISH COMBO, TOTAL SCORE = rate + (total/24000*100)/(turns/9) + finish*100/(turns/9) (the divide by zero is unguarded in the original), plays the jingle by total (< 200 -> 0x4c00, < 270 -> 0x4c02, else 0x4c01 on slot 0x17), and RETRY returns to the level select, QUIT leaves to the title (mode 5, the table above).
- The two screens: `practice_level_select` and `result_screen` are drawn in font 2, palette 0; the English x column of `0x80055a50..0x80055a8c`: PRACTICE 176, SELECT 88, RESULT 196, RETRY 78, QUIT 88, the tile width 94; the strings from their tables; the level arrows are the HUD's direction icons, row 1, at x 0x114 / 0xd6, y 0x6a; the values at x 0x180.
- The play's HUD (`beat_bar_hud`): the bar (the yellow frame, the grey playhead, the white press mark, the green confirm window, the subtracted grey backing, in the OT's reversed order), LEVEL / POINTS / REST BEATS on the other side, the turn's message (MISS / DANCIN! / INPUT MISS, font 1, 30 ticks) and `level_up_banner`'s LEVEL UP! / MAX LEVEL! GREAT!!! (palette 4). The white press mark is the playhead's x at the last face-button press: the pad record's newly-pressed word `& 0xf0` at `0x80032b4c`, Triangle / Circle / Cross / Square in the byte-swapped order. The result's choice tile is the ABR-0 half blue of `tile_draw`.
- `fn_800259b4` is `pause_check` (called after the HUD in phases 0..2; `mode22_run` calls it at `0x80032858` / `0x8003289c` and `pause_menu` at `0x800328c0`): practice opens the battles' RETRY / QUIT pause on Start (or a missing pad).

## The credits (modes 25/26)

The credit table is in `BIN1/ENDING.DBI` (payload loaded at `0x8009cca8`; table `0x8009e71c`, 12-byte records `{s16 x; u16 y; u16 palette; u16 0; char *str}`; the table ends at a null string pointer, 169 lines on the E disc, y 63 .. 6119, the last two the closing line (x 40) and the publisher's name (x 70), a few lines are single glyph codes >= 0xb1 for the overlay's own symbols). The scroll is the overlay's: one pixel per tick, a line at `y + 0x100 - ticks`, text from x `0xa2`; the scroll stops after `0x186c` ticks (the tick counter `0x80193168` stops, flag `0x8019316c`, the text freezes; `0x8009df68..0x8009dfa4`); the screen is left at the end of song 0xf (`fn_8003c8d4(0xf, 0)`; inferred to be the credits music) or on the active player's Start (mode 26's exit), then the title. A cleared run goes ending movie -> credits -> title.

Pictures (disasm `0x8009dfb4`..`0x8009e0c8`): page `n = ticks / 0x226` draws one SPRT at (0, 8), the TexEntry's own size (152 x 240), from the table at `0x8009e1dc` for pages < 3 and `0x8009e32c` for the rest, with brightness `128 * t / 50` for `t < 50`, `128 * (0x226 - t) / 50` for `t >= 500`, else `0x80` (`t = ticks % 0x226`). The page counter `0x80193160` advances while it is below 12 (disasm `0x8009deec`..`0x8009df10`, `0x8009dfb4`), so it reaches 12, and page 12 draws no picture (`slti a0, 0xc` skips the draw); its page time `0x80193164` is not reduced further. After 12 x 0x226 = 6600 ticks (132.7 s) the screen is black but for the text's tail until song 0xf ends (147 s on PAL).

The twelve pictures are the 152 x 240 8bpp strips of `DFS1/ENDING.BPE` (a BPE-wrapped DFS of 18 entries: 0, 1, 2 and 9..17 = HEAT, FRIE, STRI, KITY, KERY, HIRO, KAPO, GAS, PINK, HAM, SYOW, ROBO, one dancer portrait each, read from the TexEntry name tables and the decoded pictures); entries 3..8 are small logo TIMs the text uses for the glyph codes >= 0xb1 (not drawn).

Font (disasm `0x8009da24`): each character is a 10 x 10 SPRT from the glyph table `0x8009e59c` (`{u, v, w, h}` from `0x20`, `w = 0`: a gap) of the sheet `DFS1/ENDING.BPE` entry 3 (4bpp 100 x 65, CLUT row 0), colour `0x80`, advance 10 (+1 after M and W); codes `>= 0xb1` are the logo glyphs (entries 4..8). The line's palette field (record +4) is 0 in every record seen.

## Battle HUD (`hud_player`)

`hud_player` (`0x8002313c`) draws: both players' prompt rows (y `0x6e`, second row `0x83`, x = `p*0x100 + 0x32` plus `(6 - n) * 0x1f` for a right-aligned row of six 0x1f-wide slots), six beat markers under each row (x `p*0x100 + 0x2f`, y - 2, 0x1f x 0x11; lit for 5 ticks after a beat onset: marker 5 on the bar's fourth beat, markers 0..4 otherwise), nothing while `beat_countdown <= 1`, in wind-up or after a finished special, and the name plates (y `0xdf`, x `0x4c` and `name_x + 0x122`, strings and offsets from the EXE: `0x80054d98`, `0x80054dd0`). Which rows show: in the free section the prompts of the move the player is on and the one before it (gated by the level); on the own turn a chain start shows chain entries 8 and 4 (codes 70 and 60), mid-chain the next entry. The icons are sprites from the common texture (`hud_sprite` calls address raw VRAM pages and cluts: see the next sections).

The HUD's text (disasm `0x8002313c`, `0x800240f4`, `0x800242a4`): `hud_player` writes the name plates in the EXE's font (font 2, y `0xdf`; player 0 x `0x4c` palette 2, player 1 x `s8[0x80054dd0 + dancer] + 0x122` palette 4) and the reset's message (font 1 palette 0, y `0xc2`, x `u16[0x80054d88 + 2 lang]` + p * 0x100 (English 108), the string `0x80054fe8[lang][0]`, 30 ticks). The original shows no score digits and no gauge bar (the score is printed only under the debug flag `hud_debug_flags & 1`, at y 0xaa / 0xba). Practice (`mode22_run`) calls neither `hud_portrait` nor `hud_stock_icons`: no name plate, level plate or stock icons there.

### When the HUD is drawn

From the disasm of mode 13's run `0x8001f4d0..0x8001f5a4` and a real intro's trace. `hud_frame` (`0x800230e0`: per player the name plate, the gauge, the stock icons, the prompt rows, the combo) is called in the play substate (`0x800674f0` = 2) every frame, and in substates 0 / 1 (the intro) only while player 1's PlayerState `+0xa` (the intro machine's state) is 2 or more (the real FRIE intro: state 2 two frames after the intro starts, substate 2 at the first beat). On the screen the HUD comes after the stage: the loading page is followed by two black game frames, then two with the stage alone, then the first with the HUD (4 vsyncs of each; the VRAM's two 512 x 256 buffers read at every vsync, `tools/trace/battle_dump.lua` `BD_VRAM`, on stages 2 and 5). The display is not turned off for them: `frame_warmup` (`set_geom_screen_rt` `0x800348a8`) is set to 0 where the load starts, so its `SetDispMask(1)` is the loading page's. From substate 3 on (the stream ended: the result, the end machine, the finale) the run calls only the dancers' state machine, so the whole HUD is gone. The substate handler runs before the frame's turn handlers, so the confirm that ends the stream evaluates no input.

## Battle banners

The banner sprites' texture is `kyotu20` (disasm `0x80027474`..`0x80027590`, rendered). The code of the `hud_sprite` calls is `clut = *(u16 *)(0x8005904c + 0x74) + 0x180` and `tpage = *(u16 *)(0x8005904c + 0x76)` (not the decompiler's `clut 0x180, tpage 0`), i.e. entry 2 of the common-texture table at `0x8005904c` (`kyotu20.tim`): the clut id plus 6 CLUT rows (`0x180 = 6 << 6`) and its texture page. `kyotu20.tim` is sub-entry 3 of `DFS1/G_COMM_<lang>.DFS` (the table's entry `i` is sub-entry `i + 1`: `kyotu00`, `kyotu10`, `kyotu20`, `kyotu12`, `kyotu13`, `controll`): a 256x256 4bpp page at VRAM (576,256) with a 16x7 CLUT at (1008,64); the banners use CLUT row 6. The other sub-entries (TIM headers): `kyotu00` image (512,256) 64x256 words, clut (960,64) 16 rows; `kyotu10` clut (976,64) 16 rows, no image; `kyotu12` clut (992,64), no image; `kyotu13` clut (1008,71) 16x7; `controll` image (896,176) 47x24 words, clut (896,200). The other `hud_sprite` call sites in `c_80022958_hud.c` show the same `0x180, 0` constants; the button/direction icons use `clut_btn * 0x40` and sample `kyotu00` (next sections).

Round banner (`hud_round_banner`, `0x80027adc`; the intro machine's state 3 for the active player while `music_clock < pre - 0xeb`, mode `0xe`): the label sprite is the word STAGE ("STAGE 1" in the first round) followed by the number `N = chart_cursor + 1`. Geometry for language 0: label `u/v/w/h` = `0x80054f40/48/50/58[lang]`, y `0x80`; digits `u = 0x80054f68[d]`, `w = 0x80054f74[d]`, `v = 0x80054f60[lang]`, h `0x11`, y `label_h + 0x6f`; the pair is centred (`x = (0x200 - total) >> 1`, `total = label_w + 0xc + digit widths`). It is shown for ticks `pre - 0x1db .. pre - 0xeb` of a ladder round.

Continue countdown (`hud_countdown`, `0x80027474`): label `u/v/w` = `0x80054ea0/a8/b0[lang]` at y `0x6c`, the digit (`step / 50`) `u = 0x80054ec0[d]`, `w = 0x80054ecc[d]`, `v = 0x80054eb8[lang]` at y `0x8a`, h `0x11`, both centred.

Name banner (`hud_name_banner`, `0x80027794`, for the turn dancer through the reaction states 1..3 and the 60-tick hold): the dancer's name sprite plus a per-language word sprite (tables `0x80054f20..0x80054f38`), at y `0x6c`. The name sprite is entry 1 of the dancer's texture DFS `PLAYER1E/P_<CODE>A1.DFS`: a 4bpp image 4*iw x 18 whose pixels spell the name (FRIE's 96 px, KAPO's 172 px), palette row 0 of its 16x2 CLUT. The name's x is `0x100 - (word width + name width) >> 1` (disasm `0x80027810`..`0x80027830`, `0x80027964`..`0x80027988`): the gap is left out of the centring. The word follows the name 12 px after it, and right after it when the language byte `0x80061498` is 4 (Spanish), whose word art (u 0, v 232, 142 x 19) begins with its own comma: `<name>,¡GANAS!`. Checked on the real Spanish game (`tools/trace/battle_dump.lua` with `BD_LANG=4`): HEAT's name 74 wide at (148, 108), the word at (222, 108).

## Prompt icons and beat markers

From the disasm `0x80023854`..`0x80023de0`, rendered. `hud_prompt_row` / `hud_beat_markers` sample `kyotu00`'s page (entry 0 of the table at `0x8005904c`: `tpage = *(u16 *)0x80059062`, 256x256 4bpp at VRAM (512,256), u0 = v0 = 0) with the palette of `kyotu12` (entry 3, `clut = *(u16 *)(0x8005904c + 0xa4)`, a palette-only TIM at VRAM (992,64), 16 rows) plus `row * 0x40`. `kyotu12` is sub-entry 4 of `G_COMM_<lang>.DFS` (a RAW entry for the archive layer: the TIM has no image). The `u`/`v` constants in `c_80022958_hud.c` are `u0 + const` with `u0 = 0`; only the clut/tpage bases the decompiler dropped need adding.

Icon rectangles, 0x16 x 0xd: circle `(0xd8, 0x40)`, cross `(0x80, 0x4d)`, directions at v `0x40` with u by the high nibble (`0x10` -> `0xac`, `0x20` -> `0x80`, `0x40` -> `0xc2`, `0x80` -> `0x96`); face bits 1 and 8 draw nothing and do not advance. Palette rows: `clut_btn` / `clut_dir` 1 normally, 0 while `beat_subtick < 9` on the matching beat (face buttons on beat 0, arrows on the others).

Beat markers, 0x1f x 0x11, semi-transparent (the tpage's ABR 0, `0.5 * back + 0.5 * front`): markers 0 and 5 at `(0x96, 0x4d)`, 1..3 at `(0x88, 0x70)`, 4 at `(0xa8, 0x70)`; palette row 3 (row 2 while lit) for markers 0..4, row 5 (row 4 lit) for marker 5.

The `kyotu13` palette (entry 4, VRAM (1008,71), 7 rows) is `+0xd4` in the level-plate and stock-icon code (`0x80024108`, `0x800242b8`).

## Stock icons and level plates

From the disasm `0x80023ef8`, `0x80024138`. Stock icons (`hud_stock_icons`): `kyotu00`'s page with `kyotu12`'s palette row `12 + highlight`, `u = frame * 0x18`, `v = 0xf0`, 0x16 wide, height 0x10 for frame 1 else 0xd, `frame = s8[0x80054d94 + beat % 4]` (phase 0 while a turn is on). Level plates (`hud_plate_p0/p1`): `tpage = kyotu00.tpage | 0x40` (ABR 2, subtractive), semi-transparent, palette = `kyotu13` (entry 4) row `level`, rectangle `u 0, v 0x90` (player 0) / `0xb0` (player 1), 0xb0 x 0x1b at (0xc, 0xd7) / (0x144, 0xd7) (`0xd7` = the name plate's bar). `kyotu13` has 7 rows (0..6).

## Combo popup

From the disasm `0x800262e0`..`0x80026628`. Both forms use `kyotu20` (entry 2: `tpage = *(u16 *)0x800590c2`, `clut = *(u16 *)0x800590c0 + row * 0x40`). Combos 2..4: the number glyph `{u, v, w, h}` = `0x80054e04[combo - 2]` and the fixed suffix `(0xb8, 0x28, 0x40, 0x18)`, palette row 4 (`0x100`), at `x2 = jx - ((gw + 0x40) >> 1)`, `y2 = jy - 0xc`, jitter +-1. Combos 5..7: `0x80054e04[combo - 1]` through the scaled-sprite emitter `0x80035678` (the quad is centred on the point: `left = x - (w * scale >> 12) / 2`), scale `rand % 16 * 0x80 + 0xc00` (0.75..1.4), palette row `|combo - 7|`, jitter +-3.

## Banner words: the sheet's vocabulary

`kyotu20` (palette row 6) decoded and viewed: the top rows hold the reaction words FREEZE!!, COOL!, CHILLIN'! (the big combo popups' sprites: `0x80054e04` entries 4..6 = COOL! (combo 5), CHILLIN'! (6), FREEZE!! (7), and entries 0..2 the digits 3, 4, 5 shown for combos 2..4 before the "Combo!" suffix; inferred from pixel dumps of the rectangles; the finale sheet's 0xc0 x 0x22 word at (0, 0x48) is FEVER TIME, also inferred). Below, on separate lines: READY and DRAW (two sprites on one line), GO!, GAME OVER, WINS!, YOU LOSE and STAGE (one line), the digits 0..9, CONTINUE ?.

That fixes the roles of the `hud_banner_*` functions (the table rectangles land on those words):

- `hud_banner_c` `0x8002710c` (y `0x80`, `u 0`, `v 0x80054e70`, `w 0x80054e78`, `h 0x80054e80`) = READY, shown from the ready clip's start (`pre - 0x1db`) to `pre + 5` (the round banner STAGE N replaces it until `pre - 0xeb` in the ladder).
- `hud_banner_d` `0x800272bc` (`u/v 0x80054e88/90`, `w 0x80054e98`, h `0x11`) = GO!, from `pre + 5` to the first beat.
- `hud_banner_a` `0x80026e08` (y `0x6c`, `u 0`, `v 0x92`, `w 0x80054e50`) = GAME OVER (the 100-tick tail after the continue countdown).
- `hud_banner_b` `0x80026f78` (y `0x80`, `u/v/w 0x80054e58/60/68`) = YOU LOSE (the turn dancer's reaction when not ahead).
- `hud_banner_result` `0x80026c5c` (y `0x80`, `u/v/w/h 0x80054e30/38/40/48`) = DRAW (a tie, end state `0x15`).
- The name banner's word (`0x80054f20/28/30/38`) = WINS!: the name banner is only for the leader. The name itself is a sprite cut from the dancer's texture page (see "Battle banners").
- `hud_banner_flash` (`0x80026660`, `u 0, v 0x48`, 0xc0 x 0x22, scaled 0.75..1.4, palette `0xc0`) is the finale's flash (the finale's open / sync / entry and the cheer's first 0x3d ticks, i.e. the music clock below 0x9a).

## Front-end music

The screens each open one XA track (`xa_cue_channel(c)` + `xa_open(c, 0)`, `.claude/docs/decomp/overlay_adver.md`, `overlay_select.md`; read from the overlays' init code, channel numbers = the song index of `formats/Audio.md`, all English): the title none; the main menu `0x1e + 2 * language`; the ladder select (`scene_kind` 1) and the versus select `0x1f + 2 * language`; the other selects (practice, dance view) and the option screen `0xc`. Each is a 124-second track (`{3,6}`, `{3,7}`, `{1,4}` in `bust_xa_songs`). The original's menu treats the song ending before any input as the idle timeout. The XA is the raw sector tree (`xa_raw_extract.py`), as for the battle songs.

## The menu label sheets' lettering

`MODESEL.DFS` entry 4 (256 x 232) holds two letter styles.

- Header style ("MODE" `(128, 36, 112 x 18)`, "SELECT" `(124, 0, 122 x 18)`): solid letters separated by empty columns: MODE 4 column runs (29, 30, 22, 18 wide), SELECT 6 by the fill colour (20, 18, 14, 18, 18, 18; two letters touch in the alpha).
- Row style (the main menu's rows: "PLAYER GAME" `(0, 72, 204 x 17)`, `(0, 89, 136)` = PRACTICE, `(0, 106, 178)` = DANCE VIEW, `(0, 184, 137)` = OPTIONS, digits "1" `(208, 72, 14)` and `(224, 72, 22)`): hollow outline letters, 17 rows, 2-px strokes, three colours (fill (200, 232, 240), a light edge (184, 232, 240), the dark edge (24, 120, 224)); neighbours share their 2-px vertical stroke and their bottom strokes touch, so a word is one column run (PLAYER 109, GAME 92). The cut rules are in `../engine/MENUS.md` "The menu font".

Inferred (not measured: the archive is not unpacked): the header words of `SELECT_E.BPE` entry 4 ("CHARACTER" `(0, 0, 190 x 18)`, "SELECT" `(0, 18, 122 x 18)`) are the header style.

The title words (palette row 1, y 6, centred with the headers' 4-pixel gap): MODE (`MODESEL.DFS` entry 4, `(128, 36, 112 x 18)`), SELECT (`(124, 0, 122 x 18)`), OPTION (`OPTION.DFS` entry 4, `(0, 18, 144 x 18)`), OPTIONS (`(0, 184, 137 x 17)`; its fill and stroke indices are the other way round from the other labels': in row 1 its most used index shows 0xce5200, the others' stroke, its second 0xffe700, the others' fill), SOUND (`(0, 36, 126 x 18)`), GAME (`(144, 18, 108 x 18)`). The option pages' header packets: page 1 SOUND at x 119 + OPTION at 249, page 2 GAME at 128 + OPTION at 240.
