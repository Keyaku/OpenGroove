# The NTSC-U build (`SCUS_942.63`) against PAL (`SCES_013.13`)

What differs between the NTSC-U EXE, overlays and disc files and the PAL ones. Disc: `proprietary/Bust A Groove/Bust A Groove (USA)/` (`.cue` / `.bin`), unpacked with `tools/formats/disc_image.py` into `proprietary/disc/ntsc-u/`. The reconstruction in `decomp/` is one tree for both editions (`#ifndef BUST_NTSC_U` blocks where they differ, `decomp/README.md` "Editions"). The address maps in `decomp/map_ntsc/` are made by `tools/editions/exe_map.py`.

## Summary

The NTSC game is the PAL game's code with the 50 Hz and 256-line adaptations undone: PAL scales NTSC's tick counts by 5/6 and its per-tick rates by 6/5, draws 256 lines instead of 240, stretches X by 1.5 instead of 1.6, calls `SetVideoMode(MODE_PAL)`, and offers five languages in its language menu where NTSC-U offers two (the other three's text and art are still on the NTSC-U disc: "Spanish and the other languages" below). The music (XA), the meshes, the animations and the stage data are the same files. Every function not listed in the per-function diff below is byte-identical up to addresses.

## The disc

- Boot file `SCUS_942.63` (`SYSTEM.CNF` `BOOT = cdrom:\SCUS_942.63;1`), same size as `SCES_013.13` (0x51800 text), entry `0x8003cc10` (PAL `0x8003cd64`).
- Same directory tree and file names, except: no `DUMMY.BIN`; an extra `STR\989STUDI.STR` (1 881 600 bytes, a logo movie). The other-locale trees (`PLAYER1F..S`, `PLAYER3F..S`, `STAGEF..S`) are on both discs (`disc_image.py --lang all` unpacks them; "Spanish and the other languages" below).
- Identical content: every `XA\DANCEXA?.XA` (the sector data; 25 sectors of `DANCEXA1.XA` differ in 2 to 280 bytes each, mastering noise) and every STR except two sectors of `OPENING.STR`. The songs are the same recordings in both regions (sector compare of bytes 24..2348).
- Same size, relocated code only: every `PLAYER1E\P_*A1.DFS` / `B1` and `PLAYER3E\P_*A3.DFS` / `B3` (the slot overlays' DBI words differ only by relocation: `-0x78` inside the overlay, the EXE map outside), every `STAGEE\ST_*.DFS` (the same, plus the clip tests below).
- Different art: `DFS1\M_LOGO.BPE` (13 563 -> 26 056 bytes), `SELECT_?.BPE` (388 713 -> 428 652 for E), `TITLE.DFS` (133 600 -> 125 408), `G_COMM_?.DFS` entry 3 (same size). See "The art" below.
- Different code: the five mode overlays `BIN1\*.DBI` (below).

## Address map

`decomp/map_ntsc/functions.tsv`: 709 PAL functions -> 198 identical, 421 relocated (only addresses differ), 84 changed, 6 PAL-only / 5 NTSC-only (five and five in the sound library, below; the sixth PAL row is `SetVideoMode`, which radare2 joins to the function before it on NTSC-U). `globals.tsv`: every absolute address paired positionally inside matched code (2 945 rows, with vote counts). `data.tsv`: the data from `0x80051270` aligned word by word. The map is mechanical; the tool's docstring states its rules.

| region | PAL -> NTSC |
|---|---|
| EXE code `0x800156c4..0x80051270` | shifts from -0x20 to -0x15c, not monotonic (-0xd4 then -0xd0; -0x15c over `0x80038438..0x8003c7bc`), -0x154 from `0x8003cd5c` (functions grow or shrink with the edits below) |
| EXE data `0x80051270..0x80055144` | `0x80051270..0x800550c4` -0x154 (-340); `0x800550c4..0x80055144` -0xd4; `0x80055144..0x80056e1c` -0x54 (the two 0x80-byte icon inserts at the steps); from `0x80056e1c` -0x58 (-88) |
| statics / BSS above the EXE image | -0x58, except fixed-address buffers (`0x80070000..`, `0x8007d5ac..`, `0x80090000..`) that do not move |
| mode overlays (`BIN1\*.DBI`) | installed at `0x8009cc50` (PAL `0x8009cca8`) |
| slot overlays | `0x801da778` and `0x801ddf94` (the words `0x8001209c` / `0x800120a0`), PAL `0x801da7f0` / `0x801de00c`: -0x78 (an entry mapped with its header: `0x801da76c`, PAL `0x801da7e4`) |
| stage overlays | `0x801e17b0`, PAL `0x801e1828`: -0x78 (every in-overlay `jal` of the twelve stages agrees) |
| card dialog atlas record | `0x800ae6e4`, PAL `0x800ae7fc` (-0x118; `ui_draw_frame`'s `lui` / `addiu`) |

Selected NTSC addresses of the documented PAL symbols: `stage_id` `0x800686fa`, chart pointer table `0x800513dc` (PAL `0x80051530`), chart streams `0x8005118c..` (PAL `0x800512e0..`), move records `0x80056700` (PAL `0x80056754`), camera solo timeline `0x800519ac` (PAL `0x80051b00`), `frame_dt` `0x800774e8` (PAL `0x80077540`), mode table `0x80051af4`, `language` `0x80061440`. The rest: `globals.tsv`.

## Timing (60 Hz)

| what | address (NTSC) | PAL | NTSC |
|---|---|---|---|
| chart streams: start tick, span M | `0x8005118c..` | PAL values | ×1.2025 (table below) |
| camera solo timeline (u16 thresholds, 129 used) | `0x800519ac` | 93, 99, 105, ... (≈ 5.83 a step) | 113 + 7k for k < 65, then 567, 574, ... |
| camera path direct rate (`duration <= 0`) | `camera_path_update` `0x8001705c` | `-duration * 6 / 5` | `-duration` |
| stage intro camera path | `camera_init` `0x80019774` | 250 ticks | 300 |
| animation clip rate | `dancer_ctrl_init` `0x800320c0`, `dancer_ctrl_tick` `0x800318d0` | 0x9999999 = 0.6 frames a tick, direct rates `x * 6 / 5` | 0x8000000 = 0.5, `x` |
| two-part move: ticks of the queued clip | `dancer_cmd` `0x80030090` | `frames * 10 / 6` | `frames * 2` |
| finale: dance start, banner end | `dancer_state_machine` `0x8001fa3c`, `end_machine` `0x800247f0` | music clock 93, 154 / 184, clip 745 ticks | 113, 174 / 204, 895 |
| demo battle length | `mode7_run` `0x8001d51c` | 1500 ticks, blink 25 of 50 | 1800, 30 of 60 |
| language menu idle | `0x80037cfc` | 1500 | 1800 |
| title idle -> demo | ADVER `adver_mode6_title` | 0x5dc | 0x708 |
| logos, ending | ADVER `adver_logo_step`, ENDING `ending_mode26_update` | `ticks / 50`, 50, 500, 550 | `/ 60`, 60, 600, 660 |
| XA song length check | `xa_music_tick` `0x8003cad8` | `music_clock / 50` s | `/ 60` |
| libsnd tick | `sound_system_init` `0x80034964` -> `SsSetTickMode` `0x8003f71c` | 4 = SS_TICK50 | 1 = SS_TICK60 |

All values are read from the bytes. The `SsSetTickMode` setter's switch stores 50 / 60 / 120 / 240.

Everything else that counts ticks (the beat clock, the matcher windows, the AI, the effects) is identical code in both builds: in NTSC those counts are 60 Hz ticks, in PAL the same numbers are 50 Hz ticks. So PAL's judgement windows are 20 % longer in time than NTSC's wherever PAL did not rescale them (inferred from the identical functions).

The chart streams (`hw[0]` start tick, `hw[1]` span M, `hw[2]` beat count N, unchanged `hw[3]`; `../mechanics/Timing.md` "How the table is built"):

| stage | PAL start | PAL M | NTSC start | NTSC M | N | NTSC ticks/beat | PAL M / 49.75 Hz (s) | NTSC M / 59.82 Hz (s) |
|---|---|---|---|---|---|---|---|---|
| 0 | 678 | 5459 | 816 | 6565 | 256 | 25.645 | 109.74 | 109.75 |
| 1 | 794 | 5209 | 955 | 6264 | 192 | 32.625 | 104.71 | 104.72 |
| 2 | 519 | 6566 | 625 | 7896 | 264 | 29.909 | 131.99 | 132.00 |
| 3 | 442 | 5209 | 532 | 6264 | 192 | 32.625 | 104.71 | 104.72 |
| 4 | 464 | 5516 | 558 | 6633 | 192 | 34.547 | 110.88 | 110.89 |
| 5 | 724 | 6614 | 871 | 7953 | 292 | 27.236 | 132.95 | 132.95 |
| 6 | 499 | 6378 | 600 | 7670 | 256 | 29.961 | 128.21 | 128.22 |
| 7 | 723 | 6151 | 870 | 7397 | 272 | 27.195 | 123.65 | 123.66 |
| 8 | 623 | 6343 | 750 | 7628 | 244 | 31.262 | 127.51 | 127.52 |
| 9 | 508 | 6822 | 612 | 8204 | 320 | 25.637 | 137.13 | 137.15 |
| 10 | 540 | 6948 | 650 | 8355 | 256 | 32.637 | 139.67 | 139.68 |
| 11 | 680 | 5628 | 818 | 6768 | 264 | 25.636 | 113.13 | 113.14 |
| 12 | 678 | 5459 | 816 | 6565 | 256 | 25.645 | 109.74 | 109.75 |
| 13 | 765 | 5209 | 920 | 6264 | 192 | 32.625 | 104.71 | 104.72 |
| 14 | 519 | 6566 | 625 | 7896 | 264 | 29.909 | 131.99 | 132.00 |
| 15 | 432 | 5211 | 520 | 6266 | 192 | 32.635 | 104.75 | 104.75 |
| 16 | 464 | 5520 | 558 | 6638 | 192 | 34.573 | 110.96 | 110.97 |
| 17 | 725 | 6615 | 872 | 7955 | 292 | 27.243 | 132.97 | 132.99 |
| 18 | 497 | 6378 | 598 | 7670 | 256 | 29.961 | 128.21 | 128.22 |
| 19 | 890 | 6142 | 1071 | 7386 | 272 | 27.154 | 123.47 | 123.48 |
| 20 | 937 | 6343 | 1127 | 7628 | 244 | 31.262 | 127.51 | 127.52 |
| 21 | 503 | 6758 | 605 | 8126 | 320 | 25.394 | 135.85 | 135.85 |
| 22 | 540 | 6948 | 650 | 8355 | 256 | 32.637 | 139.67 | 139.68 |
| 23 | 680 | 5628 | 818 | 6768 | 264 | 25.636 | 113.13 | 113.14 |

NTSC M / PAL M is 1.2024..1.2026 for all 24 (mean 1.20254), not 1.2. Divided by the consoles' real vblank rates (PAL 53.203425 MHz / (3406 × 314) ≈ 49.75 Hz, NTSC 53.693175 MHz / (3413 × 263) ≈ 59.82 Hz; ratio 1.20244) the two spans agree to 0.01 s, so the charts were converted to keep the same song time on hardware. Fitted against the songs, the PAL charts lock to 49.749 ± 0.004 Hz and the NTSC-U ones to 59.825 ± 0.005 Hz (`../mechanics/Timing.md` "The tick rate"). A port that runs PAL's ticks at exactly 50 Hz drifts 0.5 % against the XA, more than a beat over a song; the engine ticks at the vblank (`../engine/REGIONS.md` "The clock").

## Display (240 lines)

- `display_init` `0x8001dda8`: `SetDefDispEnv` / `SetDefDrawEnv` 512 × 240 (PAL 256), and no screen window: PAL also sets `pad0 = 1` and `screen = (0, 16, 0, 256)` on both DISPENVs. `main_loop` does not call `SetVideoMode` (PAL `fn_800459f0(1)`, MODE_PAL); NTSC's library copy at `0x8004589c` is unused.
- `gfx_state_init` `0x800348f8`: `SetGeomOffset(256, 120)` (PAL 128).
- `camera_matrix_build` `0x80016cd4`: the VIEW X stretch is `0x199a` / 4096 = 1.6 (PAL `0x1806` = 1.5015; `../Rendering.md`).
- Culling: `stage_draw` and `render_driver` test `y < k + 240` (PAL 256); every stage overlay's sprite clip tests (`slti 0x100`, 4 or 8 per stage, none in GAS / KERY / PINK / STRI) are `0xf0`; ST_HIRO has one `li 0x100` -> `0xf0` and one y `0x4f -> 0x47`.
- Every 2D y position in the HUD, banners, pause menu, dialogs, loading page, practice and result screens, the view-mode dialog and the mode overlays moves up, mostly by 8 (centre 0x80 -> 0x78), the bottom plates by 18, the card dialog box by 8 and 16 lines shorter. The values are in the `BUST_NTSC_U` blocks of `decomp/`.
- Two HUD gaps: the name banner's and the round banner's label-to-word gap is 8 pixels (PAL 12).

## Front end and save

- Language menu (mode 30, `0x80037cfc`): ENGLISH and ESPAN{OL only, rows 10 / 14 / 16, row -> language code `{0, 4}` at `0x80056dc0` (PAL `{0..4}`, five rows). The menu's names FRANC|AIS / DEUTSCH / ITALIANO are not in the EXE; the JOCYUS F / G / I / S and G_COMM F / G / I / S paths are, and so are the F / G / I game texts ("Spanish and the other languages" below).
- The demo battle's 30 s timeout leads to mode 3 (the opening movie); PAL leads to mode 1 (the logos). A pad press goes to the title in both. `mode7_teardown` `0x8001d7d4`.
- Memory card: file `bu00:BASCUS-94263` (PAL `bu00:BESCES-01313`); the block is 0x300 bytes: a 0x200-byte template (save header with icon flag 0x13 = three frames, three 4 bpp icon frames; the template at `0x80054ef0` holds PAL's single frame as its second, the other two are the 0x80-byte inserts at `0x80054f70` / `0x80055070`), then the two 0x80-byte payload copies at 0x200 / 0x280. PAL: 0x200 bytes, one frame (flag 0x11), payload at 0x100 / 0x180. `card_save_block` `0x8002b16c`, `card_load_block` `0x8002b520`. Same payload layout (`../mechanics/Runs.md`).
- The dialog message y tables (`0x80055414`): 112 / 106 / 96 (PAL 126 / 116 / 108).
- HUD art widths (u8 per language, `../mechanics/FrontEnd.md`'s banner tables): GAME OVER `0x80054cfc` English 178 -> 181, Spanish 194 -> 205; YOU LOSE `0x80054d14` English 144 -> 150. The NTSC `kyotu` words are drawn wider (bytes; the art itself is not compared).

## The art

`tools/editions/art_diff.py` (`tools/README.md`) decodes both discs' archives and compares every differing TIM (output under the git-ignored `proprietary/re/ntsc_art/`). Each NTSC-U image is matched against every PAL image and every vertical offset (transparent texels counted as the black screen they show); the numbers are the mean colour difference out of 255. The "observed" column describes the pictures by eye.

| file | entries | NTSC-U against PAL (numbers) | observed |
|---|---|---|---|
| `M_LOGO.BPE` | 0..9: five logos, left and right 256-wide halves | NTSC-U logo k is PAL logo k + 1, the same picture 8 lines lower in PAL's 256 lines (centred): 0.4..11.7 out of 255 (entries 2k, 2k + 1 against PAL's 2k + 2, 2k + 3). PAL's first logo has no NTSC-U counterpart. NTSC-U's last (entries 8, 9, 8 bpp) matches nothing (≥ 43). | PAL: its publisher's card, then four company logos. NTSC-U: the same four, then a panel with the title's logo, its publisher's logo and a trademark line. |
| | backgrounds | PAL's four logos fill with `0x8000`, black with the STP bit, which draws opaque black. NTSC-U's use `0x0000`, which the GPU skips as a transparent texel, showing the cleared (black) screen. Both look black on the console; the difference is the encoding (the palettes). | PAL black, NTSC-U looks transparent |
| `TITLE.DFS` | 0, 1: the 8 bpp title halves | 240 lines; best at 8 lines down (26..28 out of 255: shading) | the shutter's shading differs, some colours of the drawn characters differ |
| | 2: the PUSH START strip | same picture | |
| `SELECT_?.BPE` (E shown; F, G, I, S alike) | 5: the shutter | 204 lines (PAL 228), best 10 lines down (35 out of 255) | both shutters; the contrast differs |
| | 6: the shutter with the Bust A Groove logo | 204 x 214 (PAL 228 x 216), best 10 lines down (38) | the logo matches in size and aspect; the shutters differ as in 5 |
| | 21..34: the fourteen dancer logos (not song titles) | same size (164 x 124); 41..60 out of 255 at the best offset: the shutter's contrast dominates | each dancer's logo over the region's shutter, practically the same but for shading and some colours. 33 (PET): PAL's colour more faded. 34 (SHOP): NTSC-U's laid diagonally, PAL's horizontally |
| `G_COMM_E.DFS`, `G_COMM_S.DFS` | 3: `kyotu20`, the HUD's word sheet | same palettes; two bands redrawn: rows 146..162, x 94..180 (GAME OVER: v 0x92, h 0x11) and rows 180..196, x 68..149 (YOU LOSE: v 180), matching the EXE's wider rectangles (GAME OVER 178 -> 181, YOU LOSE 144 -> 150) | the position of the words OVER and LOSE |

## Spanish and the other languages

The NTSC-U disc's Spanish is PAL's Spanish: no word differs. Byte compares of both trees (`proprietary/disc/pal` against `proprietary/disc/ntsc-u`):

- **The EXE's text.** Every word of the data `0x80051270..` that points at a printable string (1 033 pointers, F / G / I / S slots of the `char *[5]` tables included), followed in each edition through `decomp/map_ntsc/data.tsv`, reaches the same string. The upper-case strings of the two EXEs are the same set except PAL's DEUTSCH, ITALIANO and FRANC|AIS (the language menu's names). So the NTSC-U EXE carries the F / G / I texts too (RE}ESSAYER, STARTSTUFE WA~HLEN, VELOCITA`, ...); only its menu does not offer them.
- **The overlays' text.** The upper-case strings of `ADVER`, `VIEW`, `SELECT`, `SELECT2P` (the option pages, the SE TEST names, the Dance View) are the same in both; `ENDING` differs in the credits' publisher section only ("Mode overlays" below), not per language.
- **The art and sound.** Identical files: `MODESEL.DFS` (the main menu's sheets), `OPTION.DFS` (the option labels), `PRACTI_S.DFS`, `JOCYUS_S.DFS` (the announcer), and every F / G / I file of `DFS1` but `SELECT_?.BPE`. `G_COMM_S.DFS` differs in entry 3 only, the GAME OVER / YOU LOSE bands, as English's ("The art" above). `SELECT_S.BPE` differs in entries 5, 6 and 21..34 only, the shutters and the dancer logos, as every language's. Every `PLAYER1S`, `PLAYER3S` and `STAGES` file differs in its code overlay entry only (`P_*` entry 3, `ST_*` entry 0), the other entries byte-identical, as in every language.
- **The music.** The XA files are the same ("The disc" above).

So one Spanish serves both editions: language S is the same text and art on either disc, its layout the edition's. F / G / I: the NTSC-U disc has their files (identical to PAL's) and their banner windows (`0x80054e30 + 8 k + language`, PAL addresses, read at -0x154: the twelve rows are equal but GAME OVER's E 178 -> 181 and S 194 -> 205 and YOU LOSE's E 144 -> 150), so they run there as on PAL; the engine offers them on NTSC-U (`../engine/REGIONS.md`).

## Mode overlays (`BIN1\*.DBI`)

| overlay | copy PAL -> NTSC | BSS | differences |
|---|---|---|---|
| GAME | 0x1 -> 0x1 | same | none |
| VIEW | 0x3285 -> 0x3265 | same | y positions; the Dance View name/clip tables move (`decomp/map_ntsc/VIEW_functions.tsv`) |
| SELECT | 0x8bdd -> 0x89bd | same | layout constants (among them 0xdf -> 0xc7, 0x21 -> 0x29, -0x20 -> -0x23, 0x6f -> 0x63, -0x6d -> -0x5d, 256 -> 240, and other row pitches); `select_mode11_init` 0xdf -> 0xc7 |
| SELECT2P | 0x67dd -> 0x67b9 | same | y positions |
| ENDING | 0x2276 -> 0x26e2 | same | credits data larger: 199 lines (PAL 169), the publisher section rewritten for NTSC-U (the text table is `0x8009e9c8`, PAL `0x8009e71c`; read by the engine's reader, `engine/src/game/credits.c`); both editions draw extra codes 0xb1..0xdd as pictures (below); page 0x294 ticks (PAL 0x226), scroll end 0x1d9c (PAL 0x186c), fades 60 / 600 (PAL 50 / 500), the scroll starts at y 240 (PAL 256); `/ 50` -> `/ 60` |
| ADVER | 0x135dd -> 0x1351d | same | mode 2 first plays a movie (substate 0: `0x800a2ca0`, `adver_movie_open(.., .., 0x4d)`; inferred to be the logo movie `989STUDI.STR`; PAL has the same step at `0x800a2d04` but its jump table never selects it), then the five logos (substates 1..5, PAL 0..4); the logo stages last 60 ticks (PAL 50) and fade by `/ 60`; the logos have no Start skip (PAL: Start jumps to substate 5); every screen set-up passes 240 to the display size (PAL 256: logos, title, ENDING), the option and card pages' rows move up (0x5e -> 0x58, 0x8b -> 0x81, 0xe4 -> 0xd4, ...); the title's PUSH START blinks every 0x20 ticks (PAL 0x1a) and idles to the demo after 0x708 (PAL 0x5dc); `adver_movie_open` sets a 0x1e0 (480) height |

Their function maps are `decomp/map_ntsc/<OVERLAY>_functions.tsv`; the C is `decomp/overlay_*.c` (flow only; the NTSC-U blocks under `BUST_NTSC_U`).

### The credits' pictures

`ending_text_draw` (`0x8009da24`) draws a code `0xb1 + k` as a picture, not a letter. It uses the k-th TexEntry of the table after the first three portraits' entries (HEAT, FRIE, STRI) and the font, at the pen plus a signed `{dx, dy}` pair from `0x8009ef14` (NTSC-U `0x8009f328`). It then advances the pen 10 like a letter. The TexEntries name five small emblem pictures (codes `0xb1..0xb5`), then the portraits from `0xb7`. They are filled at load from `ENDING.BPE` in order, so codes `0xb1..0xb5` are its entries 4..8: 44x33, 188x10, 216x10, 108x54, 72x15 pictures (the entry order is inferred from that fill order).

| | PAL | NTSC-U |
|---|---|---|
| lines using the codes | 6 (0xb2 x 4, 0xb3, 0xb5) | 7 (0xb2 x 4, 0xb3, 0xb4 x 2; no 0xb5) |
| `0xb4` | not used | where PAL's last line names its publisher, after the closing line |
| `0xb4`'s offset | (0, 10) | (0, 16) |

`ENDING.BPE` is the same file in both editions. The engine draws codes `0xb1..0xb5` (`app/frontend_draw.c` `bust_fe_draw_credit_text`) with the offsets extracted from the disc. On NTSC-U the text scroll starts at y 0xf0 (PAL 0x100).

## Libraries

- `SetVideoMode` / `GetVideoMode` (PAL `0x800459f0` / `0x80045a04`, NTSC-U `0x8004589c` / `0x800458b0`): NTSC never sets the mode.
- The sound library around `0x80042a04..0x80043160` is identical up to addresses. Aligned instruction by instruction, PAL `0x800429f0..0x80043240` and NTSC-U `0x8004289c..0x800430ec` are 532 words of the same normalised code. The 6 PAL-only / 5 NTSC-only rows of `functions.tsv` are radare2 cutting the region into functions at different places, not differences. The libraries are the same code; only PAL's call of `SetVideoMode` differs.

## Method and limits

`exe_map.py` compares instructions with jump targets, `lui` of a KSEG0 address and address low halves masked, so it can call a function `relocated` while a size derived from two addresses changes with the data around it (the card template copy's end pointer is the one case: the only data inserts are the two icon frames). A register-relative constant (`y + 0x55`) that differs by a non-relocation amount is caught and makes the function `changed` (`render_driver` is the one case).

## Other editions

The Japanese first edition is surveyed in `japan.md`.
