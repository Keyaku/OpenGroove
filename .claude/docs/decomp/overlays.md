# Overlays

Which disc file holds the code of each mode, and how it is loaded. Basis: REA/Ghidra over per-overlay ELF wrappers made by `tools/decomp/psx_blob_to_elf.py`, plus byte reads of the EXE and the disc. Per-overlay notes: `overlay_adver.md`, `overlay_select.md`, `overlay_ending.md`, `overlay_view.md`, `overlay_stages.md`, and the dancers' slot overlays (`P_<CODE>A1.DFS` entry 3) in `overlay_dancers.md`. The front-end flow built from these: `../mechanics/FrontEnd.md`.

## Three overlay families

| family | disc file | install | loader | holds |
|---|---|---|---|---|
| mode overlays | `BIN1\{GAME,VIEW,SELECT,SELECT2P,ENDING,ADVER}.DBI` | `overlay_install(blob, 0x8009cca8)` | mode 31 `0x80030bf0` -> `0x80030b84(index)` | handlers of the modes that are not in the EXE |
| stage overlays | `STAGEE\ST_<CODE>.DFS` entry 0 (a `DBI_` blob) | payload at `0x801e1828`, code from `0x801e182c` | the scene loader (`f_8003586c.md`) | per-stage setup, floor, sky, props, lights |
| slot overlay | `PLAYER3E\P_<CODE>A3.DFS` / `PLAYER1E\P_<CODE>A1.DFS` DBI entries | `0x801da7f0` (loader `0x8003a338`) and `0x801de00c` (loader `0x8003a4d8`); `0x801da7e4` is where a DBI entry's 12-byte header sits when the entry is mapped whole with its payload at `0x801da7f0` (Inferred: which of A1 / A3 each loader takes was not traced) | the dancer loader | per-dancer init and render hooks (`.claude/docs/decomp/Functions.md`) |

Only one mode overlay is resident at a time: every one is installed at the same address `0x8009cca8`, so the mode-table addresses `0x8009xxxx/0x800axxxx` mean different code depending on which overlay mode 31 last installed. The stage and slot overlays live above them (`0x801da7f0+`) and are independent of the mode overlay.

## The DBI container

| offset | field | note |
|---|---|---|
| +0x00 | `DBI_` | magic, checked by `is_dbi` `0x8001e80c` |
| +0x04 | copy size | payload bytes copied |
| +0x08 | zero size | bytes cleared after the payload (the overlay's BSS) |
| +0x0c | payload | copied to the destination |

`overlay_install(blob, dest)` is `0x8001e768`: `memcpy_words(dest, blob+0xc, copy)`, clear `zero` bytes, `DrawSync(0)`, `FlushCache` inside `EnterCriticalSection`. The sizes below are the file headers.

| index | file | copy | zero | image end | BSS end |
|---|---|---|---|---|---|
| 0 | `GAME.DBI` | 0x1 | 0x13a547 | `0x8009cca9` | `0x801d71f0` |
| 1 | `VIEW.DBI` | 0x3285 | 0x13a8c3 | `0x8009ff2d` | `0x801da7f0` |
| 2 | `SELECT.DBI` | 0x8bdd | 0x124fec | `0x800a5885` | `0x801ca871` |
| 3 | `SELECT2P.DBI` | 0x67dd | 0x125023 | `0x800a3485` | `0x801c84a8` |
| 4 | `ENDING.DBI` | 0x2276 | 0xf4252 | `0x8009ef1e` | `0x80193170` |
| 5 | `ADVER.DBI` | 0x135dd | 0xf4324 | `0x800b0285` | `0x801a45a9` |

- `VIEW`'s BSS end `0x801da7f0` is exactly the load address of the slot overlay: the VIEW overlay's BSS runs up to the slot overlay.
- `GAME.DBI` carries a 1-byte payload and a 1.3 MB BSS: loading it only clears the area above `0x8009cca9` (it is the "no overlay" state for the EXE-resident battle modes). Inferred: the payload is not code.
- File name table: `char *[6]` at `0x80055960` (strings `bin1\game.dbi` ... `bin1\adver.dbi` at `0x800120fc..0x800120a8`), in the order of the index column.

## The loader (mode 31)

`0x80030bf0`: `fn_8003c86c()`; `0x80030b84(scene_overlay)`; `fn_80034f84()`; `mode_index = scene_next_mode`. `scene_next_mode` is `0x800693c8` (= `scene_arg_a`, `scene_exit_kind`) and `scene_overlay` is `0x800693cc` (= `scene_arg_b`, `scene_exit_arg`). `0x80030b84(i)`: `do { cd_load_file_sync(name[i], stack_buf); } while (!is_dbi(stack_buf)); overlay_install(stack_buf, 0x8009cca8)`. The stack buffer is 86 080 bytes. Every screen leaves by storing `mode_index = 0x1f` with the two words set. A transition that keeps the same overlay (title -> main menu 6 -> 9, main menu -> option 10 -> 19, option -> main menu 20 -> 9) writes `mode_index` directly instead.

## Mode -> overlay map (all 32 slots of `0x80051c48`)

| mode | handler | where | role |
|---|---|---|---|
| 0 | `0x8001dcc0` | EXE | boot, sets 0x1d |
| 1 | `0x800a2bac` | ADVER | publisher logos: init |
| 2 | `0x800a2c88` | ADVER | logos: update (5 logos) |
| 3 | `0x800a32ec` | ADVER | opens `\STR\OPENING.STR;1` |
| 4 | `0x800a3334` | ADVER | movie playback |
| 5 | `0x800ad038` | ADVER | title: init |
| 6 | `0x800ad0f0` | ADVER | title: PUSH START |
| 7, 8 | `0x8001d14c`, `0x8001d280` | EXE | attract-mode battle (`b_8001be08.md`) |
| 9 | `0x8009d6f4` | ADVER | main menu init |
| 10 | `0x8009d96c` | ADVER | main menu update |
| 11 | `0x8009ced4` | SELECT | 1P dancer select init |
| 12 | `0x8009d314` | SELECT | 1P dancer select update |
| 13, 14 | `0x8001f15c`, `0x8001f260` | EXE | 1P battle ladder |
| 15 | `0x8009ce2c` | SELECT2P | versus select (dancers + stage) init |
| 16 | `0x8009d298` | SELECT2P | versus select update |
| 17, 18 | `0x8002142c`, `0x800214bc` | EXE | two-player battle |
| 19 | `0x800a339c` | ADVER | option screen init |
| 20 | `0x800a3570` | ADVER | option screen update |
| 21, 22 | `0x80032388`, `0x80032460` | EXE | practice |
| 23, 24 | `0x8003c73c`, `0x8003c3a8` | EXE | dance view (calls the VIEW overlay hooks) |
| 25 | `0x8009ddb4` | ENDING | credits init |
| 26 | `0x8009deb0` | ENDING | credits update |
| 27 | `0x8009d5c4` | ADVER | ending movie open |
| 28 | `0x8009d66c` | ADVER | ending movie play |
| 29, 30 | `0x800383a0`, `0x80037e1c` | EXE | language menu |
| 31 | `0x80030bf0` | EXE | overlay loader / scene switch |

The handler address was tested against each extracted overlay image; it starts a function (an `addiu sp,sp,-N` prologue, or the first instruction of a leaf) in the named overlay and falls in data or mid-function in the others. The modes 9/10 and 27/28 addresses are in the range of ADVER, ENDING and SELECT alike; they are ADVER's by the prologue test and by the mode-31 arguments that the other screens pass (`FrontEnd.md`).

## The picture's rate

The main loop presents one picture a pass and waits `VSync(clock_mode)` first (`b_8001be08.md` "Main loop 0x8001d964"; `clock_mode` is `0x80067400`), so `frame_pace` (`0x800615d0`, the ticks the pass took) and `frame_dt` follow it. Every store to `clock_mode` is in a mode's init or in a function a mode's init calls: ADVER's `movie_open` `0x800ac6d0` stores 0 at `0x800ac9f4` (called from the mode-3 and mode-27 inits), and ADVER's `0x800a2d04` (a movie function no code or pointer reaches) stores 0 at `0x800a2da4` (a scan of the PAL executable and the five mode overlays for `sw` to `0x7400` under `lui 0x8006`):

| `clock_mode` | stored by | the screens |
|---|---|---|
| 2 | `mode7_init` `0x8001d14c`, `mode13_init` `0x8001f15c`, `mode17_init` `0x8002142c`, `mode22_init` `0x80032388` (practice), `view_mode_init` `0x8003c73c` | every battle: the attract battle, Story, versus, practice, the Dance View |
| 0 | `0x8001dcc0` (`mode0_boot`), `0x800383a0` (`language_menu_init`), ADVER's logo init `0x800a2bac` (store at `0x800a2bdc`), `movie_open` `0x800ac6d0` (`0x800ac9f4`), title init `0x800ad038` (`0x800ad064`), SELECT `0x8009cef8`, SELECT2P `0x8009ce48`, ENDING `0x8009dde4` | the front end: logos, movies, title, main menu and options (ADVER's, under the title's 0), the selects, the language menu, the credits |

`VSync(2)` returns two vblanks after the last one, `VSync(0)` at the next: a battle's picture changes once a game frame (every second vblank: 25 Hz on PAL, 30 on NTSC-U, whose stores are the same), the dancers, the camera, the stage, the effects and the HUD alike; the front end draws every vblank (50 / 60 Hz). Inside a battle a stage's own data can step slower (HAM's figure's keys, `clock >> 2`: 12.5 Hz, `../engine/STAGES.md` "Smooth stage motion"). The engine's PS1 types draw that way (`../engine/ARCHITECTURE.md` "The frame rate").

## Stage overlays (12)

`ST_<CODE>.DFS` entry 0: header `{DBI_, copy, zero, tag}`, then code. `tag` is the first payload word and equals `0x26 + stage_id` for all twelve (the numbers 0x26..0x31 are the twelve stage ids shifted). Not known: what the EXE uses the tag for; it may be the stage's XA music channel. The EXE reaches them through two 12-entry tables indexed by stage id: setup `0x8005901c`, per-frame `0x80056dd0`. For every stage both entries lie inside that stage's own `[0x801e1828, 0x801e1828 + copy)` range. All twelve ranges start at `0x801e1828`, so an id's two entries fall inside 1 (ROBO) to 12 (STRI) files' ranges; the order is fixed by the tag (`0x26 + id`) and by both entries being function starts (each follows a `jr ra` epilogue) only in that stage's own file, which gives exactly one file per id (the order below; also `tools/stage/emu_floor.py` `STAGE_IDS`):

| id | code | copy | zero | tag | setup | per-frame |
|---|---|---|---|---|---|---|
| 0 | HEAT | 0x3279 | 0x1f1b | 0x26 | `0x801e4710` | `0x801e3604` |
| 1 | STRI | 0x130b | 0xc13 | 0x27 | `0x801e2888` | `0x801e2654` |
| 2 | FRIE | 0x3357 | 0x1175 | 0x28 | `0x801e469c` | `0x801e3584` |
| 3 | HAM | 0x298e | 0x68c | 0x29 | `0x801e3bb0` | `0x801e21dc` |
| 4 | KERY | 0x2240 | 0x1e7f | 0x2a | `0x801e35c0` | `0x801e2298` |
| 5 | SYOW | 0x37fb | 0xce1 | 0x2b | `0x801e4c78` | `0x801e3ad0` |
| 6 | PINK | 0x1dda | 0x84e | 0x2c | `0x801e33ec` | `0x801e2978` |
| 7 | KITY | 0x340c | 0x2030 | 0x2d | `0x801e4874` | `0x801e303c` |
| 8 | HIRO | 0x2ed4 | 0xfc | 0x2e | `0x801e43a8` | `0x801e3bcc` |
| 9 | GAS | 0x3d4a | 0x856 | 0x2f | `0x801e4258` | `0x801e2340` |
| 10 | KAPO | 0x2f1d | 0x5f7 | 0x30 | `0x801e4404` | `0x801e2f34` |
| 11 | ROBO | 0x46ca | 0x11a4 | 0x31 | `0x801e58e8` | `0x801e4cfc` |

Stage ids 12 and 13 (dancers PET and SHOP) map to stage 5 and 3 (`mode17_init`, `b_8001be08.md`). Details: `overlay_stages.md`.

## Data regions

The data regions inside each overlay image (texture-name tables, glyph tables, draw-geometry tables) are described by address in the per-overlay docs, not decoded; the credit text is decoded (`ntsc.md`). The slot overlays are covered by `overlay_dancers.md` (hand commands, attack effects).
