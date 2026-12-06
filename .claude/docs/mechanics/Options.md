# The original's options and its save system

What the original's option screen offers and what its memory card save holds. The engine's own settings are described in `.claude/docs/engine/`.

## The option screen

The option screen's code is `BIN1\ADVER.DBI` (overlay index 5, modes 19/20 at `0x800a339c` / `0x800a3570`, `decomp/overlay_adver.md`, `FrontEnd.md`); `DFS1/OPTION.DFS` (382 624 B: one SEDT audio bank and thirteen TIMs) is its art, and the overlay's code is a DBI blob of the kind the stage overlays use. The EXE carries only the string tables, the card I/O and the save payload format. The top-level game loop dispatches on a mode byte through a 32-entry handler table at `0x80051c48..0x80051cc7` (`decomp/overlays.md`); the handlers marked "no" below are in the mode overlay, loaded by mode 31 (`0x80030b84`) and called from the main loop's dispatch (`0x8001da68`–`0x8001dac0`):

| mode | handler | in the EXE? |
|---|---|---|
| 0 | `0x8001dcc0` | yes |
| 1–6 | `0x800a2bac`…`0x800ad0f0` | no (overlay) |
| 7 | `0x8001d14c` | yes |
| 8 | `0x8001d280` | yes |
| 9–12 | `0x8009d6f4`…`0x8009d314` | no (overlay) |
| 13, 14 | `0x8001f15c`, `0x8001f260` | yes |
| 15, 16 | `0x8009ce2c`, `0x8009d298` | no (overlay) |
| 17, 18 | `0x8002142c`, `0x800214bc` | yes |
| 19, 20 | `0x800a339c`, `0x800a3570` | no (ADVER) |
| 21, 22 | `0x80032388`, `0x80032460` | yes |
| 23, 24 | `0x8003c73c`, `0x8003c3a8` | yes |
| 25, 26 | `0x8009ddb4`, `0x8009deb0` | no (ENDING) |
| 27, 28 | `0x8009d5c4`, `0x8009d66c` | no (ADVER) |
| 29, 30 | `0x800383a0`, `0x80037e1c` | yes |
| 31 | `0x80030bf0` | yes |

The option menu has four rows (SOUND, GAME, MEMORY CARD, exit):

- SOUND: `alt_song_flag` (`0x800615d4`), `mono_mode` (`0x800615cc`), `cd_volume` (`0x80097a9a`, 0..0x7f step 4, default 0x7f), `master_scale` (`0x80077658`, 0..0x1000 step 0x80, default 0x1000), plus a test-music and a test-sfx row.
- GAME: `difficulty` (`0x80068762`, 3 values) and `hud_prompts_on` (`0x80068768`).
- MEMORY CARD: the EXE's `card_save_ui` / `card_load_ui`.

There is no DISPLAY, ZOOM, LANGUAGE or camera row in this overlay. The label atlas in `OPTION.DFS` (entries 4 and 9: `STAGE SELECT · OPTION · GAME · SOUND · MEMORY CARD` and `LANGUAGE · MEMORY CARD · SOUND · DISPLAY · OPTIONS`) names more than the overlay uses; the items' values are drawn from the overlay's BSS and are not in the art. The art itself (materials, packets, plates, page 0's rows SOUND / GAME / MEMORY CARD) is in `FrontEnd.md` "Option screen".

The EXE's localized string table at `0x80055480` (253 entries) holds five languages per id (language byte at `0x80061498`, 0..4 = E/F/G/I/S); `table[id*5 + lang]` holds only for indices < 105, past that some strings take extra slots. English option strings are at indices 168 VOCAL, 173 INSTRUMENTAL, 178 STEREO, 183 MONAURAL, 188 VOLUME, 193 TEST, 198 DEFAULT, 203 EASY, 208 NORMAL, 213 HARD, 218 ON, 223 OFF (5 language slots each). No code in the EXE references these option strings; the overlay consumes them.

The original has no graphics settings: the GPU is set up through the stock PsyQ libgpu (`SetDisplayMode` at `0x8004eca0`, reached through the vtable at `0x80061110`) and the game never offers a user-selectable mode; the PAL/NTSC flag at `0x8006115a` is a build-time constant. There is no button-reassignment table (the pad is read raw and the four face buttons are hard-coded), and only one `controll.tim` icon set exists.

## The save system

All the card I/O is EXE-resident (unlike the option screen). The BIOS trampolines are at `0x80050c10`–`0x80050cf0`, each a four-instruction stub that jumps into the BIOS's B-function dispatcher (`0xb0`; `0x80050cf0` is a C-function stub).

| the game's own layer | role |
|---|---|
| `0x8002b8c0` | the card module's init: nine buffers |
| `0x8002b130` | patches the port digit of the card path; 0 / -1 |
| `0x8002b084` | the card probe: 0 = OK, 1 = new/unformatted, 2 = no card (timeout), -1 = error (`.claude/docs/decomp/d_80029fb0.md`; there is no 3) |
| `0x8002b15c` | format the card (BIOS `format("bu00:")`, then reload) |
| `0x8002b1e8` | file-exists test: open the save file read-only and close |
| `0x8002b23c` | write the save block (create if absent, write 0x200 bytes, read back and compare) |
| `0x8002b5f0` | read the save block (two payload copies, checksum, 0x2a bytes restored) |
| `0x8002b5a8` | the XOR checksum |
| `0x8002b76c` | the probe, retried up to four times while it returns -1 |
| `0x8002b7c4` | the format, retried up to four times |
| `0x8002b818` / `0x8002b86c` | the save (b818 -> b23c) and load (b86c -> b5f0) wrappers, retrying four times |
| `0x8002ba80` | the card UI's state machine (the jump table at `0x800114a8`) |

### The file and the block

The card file is **`"bu00"`** (the data at `0x80055030` reads `"bu00:BESCES-01313"`, and the first part is the card file name; the rest is the disc's own directory label, used by the CD-file open at `0x8002b180`).

The block header template is at `0x80055044`: the magic `'SC'` plus a u16, then the **64-byte title `ＢＵＳＴ　Ａ　ＧＲＯＯＶＥ`** in Shift-JIS — the name the PS1's browser shows on the card (header and icon: `formats/SaveIcon.md`). The block is **one 8 KB block**: the UI message id 21 is `1 BLOCK IS REQUIRED TO SAVE THIS GAME`.

### The payload

The block's 256-byte payload is the game's own save data, copied to and from `0x80051c04`; only the first `0x2a` bytes are copied (the clear/unlock record and the settings). The field table is in `Runs.md` "The clear / unlock record". The card holds one file, one block, and no high scores, attract loop or videos.

The **checksum** is an XOR over 31 words, with the result in the 32nd:

```
sum = 0
for i in 0..30: sum ^= *(u32 *)(base + 4*i)
if (*(u32 *)(base + 31*4) != sum) -> corrupt
```

### The card UI's messages

| the original's message | id |
|---|---|
| `MEMORY CARD IS NOT INSERTED` | 0 |
| `MEMORY CARD ERROR` | 1 |
| `LOAD OK !` | 2 |
| `NO BUST A GROOVE SAVES FOUND` | 3 |
| `FAILED TO SAVE` | 4 |
| `MEMORY CARD 1 IS UNFORMATTED` | 5 |
| `FAILED TO LOAD` | 13 |
| `SAVE OK !` | 20 |
| `1 BLOCK IS REQUIRED TO SAVE THIS GAME` | 21 |
| `NO BLOCKS ARE AVAILABLE` | 22 |

The port's save follows this in `engine/src/app/save.c` (`.claude/docs/engine/`).

## Facts about the settings bytes

- `0x80068772` is not a settings byte: it is the high halfword of the u32 at `0x80068770` (`moveset_index[0]`, `Runs.md`), and no instruction in the EXE references it. The byte at `0x8006876e` is `tempo_byte_saved`, a copy of `cd_volume` taken at mode init (`decomp/b_8001be08.md`).
- `cd_volume` (`0x80097a9a`) is the XA/CD volume level, not a tempo and not a speed (the chart's rate comes from its own header's `M/N`): `0x8003cd18` scales it by the remaining fade fraction (`fade * 0x1000 * cd_volume / fade_len >> 12`) and passes the result to `0x8003cb14`, which feeds CdMix (read from the disassembly). The divisor is 127, not 128: the magic `0x81020409` with `sra 6` is the exact reciprocal of ÷127.
- Payload byte `+0x22` (`0x80051c26`) is the card's copy of the alternate-song flag `0x800615d4`; the card load assigns it (`d_80029fb0_card.c`).

## The alternate song

The chart table at `0x80051530` has 24 entries (read from the EXE streams): `stage + 12` (12..23) are the instrumental song's charts of all twelve stages, selected by `alt_song_flag` (`0x800615d4`) in `beat_table_build` (`0x800253d0`); the music channel is `stage + 0x10` (`0x80021954`). Headers of 12..23 (start tick, M, N, first code): 12 `678 5459 256 64`, 13 `765 5209 192 32`, 14 `519 6566 264 64`, 15 `432 5211 192 96`, 16 `464 5520 192 32`, 17 `725 6615 292 96`, 18 `497 6378 256 96`, 19 `890 6142 272 72`, 20 `937 6343 244 64`, 21 `503 6758 320 128`, 22 `540 6948 256 64`, 23 `680 5628 264 32`. The move codes of chart `k + 12` equal those of chart `k` (read back, all twelve). The alternate song scales the XA volume by a per-stage factor (`k = 0xe6`, GAS `0xcd`, ROBO `0xd2`, against the song's `0xe1`: `beat_table_build` sets `cd_volume = k * saved / 127`, else `225 * saved / 127`, `saved` being the player's volume; the factor is a volume, not a tempo). Engine: the generated `stages/<code>.bdat` `alt_volume`, read from the immediates at `0x80025404`..`0x80025420`, and `main.c` `round_base` plays the alternate song at `alt_volume / 0xe1` of the song's level. Engine: `game/chart` (24 headers, shared codes), `engine/tests/test_battle.c`.
