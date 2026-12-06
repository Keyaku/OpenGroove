# ADVER.DBI (overlay index 5): logos, movies, title, main menu, option screen, ending movie

Image `0x8009cca8..0x800b0285` (copy 0x135dd), BSS to `0x801a45a9`. 85 functions decompiled (`tools/decomp/psx_blob_to_elf.py --auto-funcs`, REA/Ghidra). Reconstruction of the control flow: `../../decomp/overlay_adver_flow.c`; symbols `../../decomp/symbols/overlay_adver.tsv` (rows `ADVER@0x...`); flow and globals: `../mechanics/FrontEnd.md`.

## Modes held

| mode | handler | state |
|---|---|---|
| 1, 2 | `0x800a2bac`, `0x800a2c88` | `mode_substate` 0..4 = logo, 5 = leave (`0x800a32ac` -> mode 3); `mode_stage` 0 fade in, 1 one tick, 2 hold, 3 fade out, 50 steps each (`mode_step`, colour = step * 255 / 50); logo pair index `0x801a4500` += 2 per logo; Start (either port) -> substate 5 |
| 3, 4 | `0x800a32ec`, `0x800a3334` | `\STR\OPENING.STR;1`, frame count 0x259, buffer `0x800b0288`; Start or Cross -> `movie_close`; `skip_present == 0` -> mode 5 |
| 5, 6 | `0x800ad038`, `0x800ad0f0` | title, see below |
| 9, 10 | `0x8009d6f4`, `0x8009d96c` | main menu |
| 19, 20 | `0x800a339c`, `0x800a3570` | option screen (20: clears the text rows (`0x8001e9dc`), calls the page's handler from `0x800aec94` by `0x801a4508` with `text_font = 2` stored in the call's delay slot (`0x800a36a0`)) |
| 27, 28 | `0x8009d5c4`, `0x8009d66c` | ending movie |

## Common conventions

- The update handlers call `set_geom_screen_rt`, and all but the title's also `sfx_tick` and `fn_8003cc30(0)` (XA/music tick); the order differs per screen (logos `0x800a2c88`: `fn_8003cc30`, `sfx_tick`, geometry; main menu `0x8009d96c` and ENDING: geometry first; option `0x800a3570`: geometry, `text_clear_all`, `sfx_tick`, `fn_8003cc30`; title `0x800ad0f0` calls only `set_geom_screen_rt`). `dt = max(frame_dt, 1)` is kept per screen (`0x801a44de`, `0x801a4518`, `0x801a45a4`).
- Text: the EXE text system (`text_put_string(0, row, str)` with `text_font`/`text_palette`, strings picked by `language`); the overlay draws its own sprites as 20-byte `POLY_FT4`-like prims (`prim_pool`, `ot_head`) in two fixed 256-wide halves for 512-wide backgrounds.
- Every screen loads its assets itself: a `DFS_`/`BPE_` file from `dfs1\` into `0x800b0288` (retry loop until the magic checks), `bpe_decode` into the 4-byte-aligned space after it, then `tex_table_load_hl(table, base, 0|1)` (a pointer table of TIM names inside the overlay) and, for screens with sound, an sfx bank from entry 0 (`sfx_bank_load_index`), freed with `sfx_banks_free_from(bank)` before leaving.

## Logos (modes 1/2)

Files: `dfs1\m_logo.bpe` (BPE, decoded after the file). The TIM-name table at `0x800ae5ec` holds the five logos' pairs (a `0.tim` and a `1.tim` name each, listed in reverse in the string area); the left half is drawn at x 0, the right half at x 0x100. The draw positions are the u/v/size words of the 0x30-byte records at `0x800ae5fa..` (stride 0x30, indexed by the logo index). In the real game's packets (`select_intro_probe.lua PROBE_MODE=2`, every fifth frame, run through `select_frame.py --ovl ADVER --entry 0x800a2c88`) the two 256 x 256 sprites stay at 128 (their clut word is (512, 9) / (512, 8) for the first logo, (512, 2) / (512, 3) for the next); the fade is a full-screen 512 x 256 subtractive tile (`0x800377f8` called at `0x800a2ed0` / `0x800a2fa0` with the rect `(0, 0, 0x200, 0x100)` and mode byte 2: a TILE with the semi-transparent bit and the draw-mode packet `0xe1000400 | mode << 5`, i.e. ABR 2) of grey `255 - step * 255 / 50` while fading in and `step * 255 / 50` while fading out, put in the ordering table before the sprites so that it is drawn over them.

## Title (modes 5/6)

`dfs1\title.dfs`; `title.tim`/`title1.tim`. State: `title_fade` (`0x801a45a6`) += dt*0x20 to 0x400 (fade-in, `0x800ad2bc`), then `title_ready = 1`; PUSH START (EXE pointer table `0x80055810`, one string per language: English "PUSH START BUTTON") is drawn when `title_blink_on == 1`, toggled every 0x1a ticks of dt; centred at x = 0x100 - width/2, y 0xa0, font 2, palette 6. `mode_substate` counts frames: > 0x5db -> 31 {7, GAME}. Start -> sfx 0x24 -> mode 9.

## Main menu (modes 9/10)

Globals (BSS): state `0x801a44da` (0 intro, 1 idle, 2 leave), substate `0x801a44dc`, dt `0x801a44de`, sfx handle `0x801a44e8`, hold timers `0x801a44ec/ee`, hold-fast flag `0x801a44f3`, cleared count `0x801a44f4`, any-cleared `0x801a44f6`, timeout `0x801a44f7`, one-pad `0x801a44f8`, sfx bank id `0x801a44f9`, cursor `0x801a44fc`; animation scalars `0x801a44c8..0x801a44f2` (slide offsets, shake, sway: transcribed per sub-state in `mechanics/FrontEnd.md` "The main menu on the real game"). The state table at `0x800ae4c8` has 3 entries (`0x8009de44`, `0x8009e494`, `0x8009e66c`); each runs a sub-table indexed by `0x801a44dc`: intro `0x800ae4d4` (4 steps), idle `0x800ae4e4` (2: wait for a press, then wait for the confirm voice), leave `0x800ae4ec` (6 steps: `0x8009e6ac`, `0x8009e78c`, `0x8009e860`, `0x8009ee14` free bank, `0x8009ee7c` dispatch, `0x8009efa4` timeout). XA channel `0x1e + 2*language` plays while the menu is up; `xa_channel == -1` before any input means the song ended -> timeout.

`adver_menu_one_pad` (`0x801a44f8`) = 0 only when `pad_id_word` (low byte status 0, high byte 0x41) and `0x800691aa` both read digital pad; otherwise item 1 is skipped by the cursor and hidden. Inferred: the two words are the two ports' pad ids.

Intro slide uses the sine table `0x80051cc8` (4096/turn) through `0x80051cc8 + 2*(angle & 0xfff)`.

Draw functions: the idle draw `0x8009efcc` calls the header `0x8009f1f8` and the five rows `0x8009f8a4` (jump table `0x8009cdf0`, per-row code `0x8009f990`, `0x800a0958`, `0x800a1c64`, `0x800a1ea0`, `0x800a239c`); the resulting rectangles are in `mechanics/FrontEnd.md` "The main menu's art" (`tools/overlay/adver_menu_layout.py`). The option page handlers (table `0x800aec94`: `0x800a3898`, `0x800a5618`, `0x800a877c`, `0x800a9ef0`, `0x800aabdc`) produce, with the page word `0x801a4508` set, the packets of page 0 (a 4-row menu: three pictures at y 77 / 122 / 167 and a text row at y 228 (string array `0x8005570c[language]`), header labels at (126, 6) and (274, 6)) and of the SOUND and GAME pages; they are not turned into engine drawing (the engine keeps its settings screen).

## Option screen (modes 19/20)

Assets: `dfs1\option.dfs`; XA channel 0xc. Page table `0x800aec94` (5 handlers). Fixed cursors/values: see `FrontEnd.md`. Edit-copy block: `0x801a4538` difficulty, `0x801a453a` prompts, `0x801a4548` alt_song, `0x801a454a` mono, `0x801a454c` volume, `0x801a454e` test music, `0x801a4550` scale, `0x801a4552` test sfx; cursors `0x801a4528` (page 0), `0x801a452a` (SOUND, 8 rows), `0x801a452c` (GAME, 3), `0x801a452e` (card, 3); page `0x801a4508`, next page `0x801a450a`, sfx handle `0x801a450c`, frame counter `0x801a450e`, vertical repeat `0x801a4510/14`, horizontal repeat `0x801a4512/16`, dt `0x801a4518`, saved copies `0x801a451a/1c/1e`, test-music channel `0x801a4520`, bank id `0x801a4556`, flags `0x801a4557/58/59` (music cue state). Row counts per SOUND row `0x800af078` = {2, 2, 0x80, 0xc, 0x1001, 0x25, 0, 0}; GAME `0x800af0e8` = {3, 2, 0}. Test-music XA channels `0x800aec64` = {0,2,1,3,4,5,8,6,9,7,10,11}. SE TEST names `0x800aed10` (`char *[0x25]`, indexed by `0x801a4552`, printed in font 3 at (361, 152)); Cross on the row plays cue `0x801a4552` (`mechanics/FrontEnd.md`). Read from the disassembly and the page handler emulated by `engine/src/extract/extract_ui.c`. Card states `0x800af1b4` = {card menu, `0x8002c1f8`, `0x8002ba80`}.
Hold-repeat: the vertical cursor repeats when `repeat_fast * -10 + 20 <= accumulated dt`; the horizontal bar-sliders (`0x800a85bc`) use `-8 * fast + 10`.
Per frame, the SOUND page re-applies `mono_mode` and `master_scale` from the edit copies and (while no test music plays) `cd_volume` from the volume bar through `0x8003cb14`.

## Ending movie (modes 27/28)

Table `0x800ae2bc`: 11 records `{char *path, u32 frames}` (stride 8), indexed by the dancer id `moveset_index[active_player]` (0..10); ids 11..13 have no movie and go straight to the credits. Read from the overlay image:

| id | file | frames | id | file | frames |
|---|---|---|---|---|---|
| 0 | `\STR\HEAT_END.STR;1` | 0x146 | 6 | `\STR\PINK_END.STR;1` | 0x142 |
| 1 | `\STR\STRI_END.STR;1` | 0x141 | 7 | `\STR\KITY_END.STR;1` | 0x141 |
| 2 | `\STR\FRIE_END.STR;1` | 0x150 | 8 | `\STR\HIRO_END.STR;1` | 0x13b |
| 3 | `\STR\HAM_END.STR;1` | 0x14f | 9 | `\STR\GAS_END.STR;1` | 0x15c |
| 4 | `\STR\KELY_END.STR;1` | 0x151 | 10 | `\STR\CAPO_END.STR;1` | 0x15e |
| 5 | `\STR\SOTY_END.STR;1` | 0x141 | | | |

The disc spells ids 4, 5, 10 `KELY`, `SOTY`, `CAPO` (KERY, SYOW, KAPO elsewhere); the roster order equals the stage-id order of `overlays.md`. Dancers 12 and 13 reuse the models of 5 and 3 but, as ids >= 11, have no movie of their own.

## STR movie player (0x800ac6d0 / 0x800aca20 / 0x800acb50)

A libpress/MDEC movie player, entirely in the overlay: `movie_open(path, buffer, frames)` clears a 0x200x0x200 VRAM area, sets `skip_present = 1`, `CdSearchFile` loops on the path, lays out ring buffers at `buffer + 0x10000 / 0x20000 / 0x25a00 / 0x36a00`, sets display 320x240 (`display_set_size(0x140, 0xf0)`), starts the decode callback (`0x800ada58(0x800acc34)`) and the CD stream (`CdControl(0x15)` / sync mode). Frame step (`0x800aca20`) presents the decoded 24x16-macroblock strips; the `skip_present` flag makes the EXE main loop skip its own present pass (the movie owns the display). `movie_close` stops the stream, restores the 512-wide display (`display_init`) and sets `skip_present = 0`. The internal layout is inferred from the setup arguments.
