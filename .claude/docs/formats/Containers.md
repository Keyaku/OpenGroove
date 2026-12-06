# On-disc container formats

The original disc's container formats: the data tree, the `DBI_` overlay containers, the `DFS_` archives and their typed sub-resources (TIM, VAB, `SEDT`), the `BPE_` compression wrapper, and the EXE's asset path and UI string tables. Address to file offset: `vaddr - 0x80010000 + 0x800`. All offsets are reproducible with `xxd` / `python3` over the disc dump.

## Disc layout

`SYSTEM.CNF` boots `cdrom:\SCES_013.13;1`. The data tree (under the disc-dump root) groups assets by purpose and language:

- `SCES_013.13` — main executable.
- `BIN1/*.DBI` — index/metadata containers (see below).
- `DFS1/*.DFS`, `PLAYER1{E,F,G,I,S}/`, `PLAYER2/`, `PLAYER3{E,F,G,I,S}/`, `PLAYER4/`, `STAGE{E,F,G,I,S}/` — `DFS_` asset containers.
- `STR/*.STR` — MDEC FMV (openings, per-character endings).
- `XA/DANCEXA*.XA` — streamed XA-ADPCM audio (the song tracks).
- `DUMMY.BIN` — padding/seek-time filler (common on PS1 discs).

Language suffix scheme on directories and many files: `E`=English, `F`=French, `G`=German, `I`=Italian, `S`=Spanish. `PLAYER2`/`PLAYER4` carry no suffix (language-independent player-2 / 4-player-mode variants). The `PLAYER1*` vs `PLAYER3*` split corresponds to player slots; `A`/`B` suffixes in filenames (e.g. `P_HIROA1` / `P_HIROB1`) are paired variants per character.

## `DBI_` container

Magic `DBI_` (`44 42 49 5f`). Header (little-endian u32 fields), the same across all six `BIN1/*.DBI`:

| Offset | Field | Notes |
|--------|-------|-------|
| 0x00 | magic `DBI_` | |
| 0x04 | copy size | the number of payload bytes the loader copies to RAM: the byte count from `0x0c` to EOF, i.e. **`filesize − 12`**. Holds for every file (VIEW `0x3285`, SELECT `0x8bdd`, ADVER `0x135dd`, ENDING `0x2276`, SELECT2P `0x67dd`). `GAME.DBI` is 13 bytes: copy size 1 (`filesize − 12`, as everywhere), zero size `0x13a547`, a one-byte payload. |
| 0x08 | zero size | the number of bytes cleared after the payload (BSS of the overlay): `overlay_install` `0x8001e768` reads `+4` copy size, `+8` zero size, payload at `+0xc` (`VIEW 0x13a8c3`, `SELECT 0x124fec`, ...). |
| 0x0c | payload start | the first word of the overlay image |
| 0x10… | rest of the overlay image | in `VIEW.DBI` (and the first 11 records of `ADVER.DBI`) it opens with a name table; see record layout below |

Record layout: names are NUL-terminated ASCII, each record zero-padded so its byte length is a multiple of 4, i.e. **stride = `align4(len + 1)`**. Examples: `WIN3` → 8 bytes, `FEVER2` → 8, `INDIVIDUAL` → 12, `ATTACK2` → 8. The table runs until the first non-printable record (start of the bulk/format region).

**The BIN1 `DBI_` files are code overlays, not indexes.** Mode 31 (`0x80030bf0`) calls `0x80030b84(overlay_index)`, which loads `bin1\<name>.dbi` into a stack buffer and `overlay_install(blob, 0x8009cca8)` copies the payload (`copy size` bytes from `+0xc`) there and zeroes `zero size` bytes after it. The name tables are string data inside the overlay image (texture names handed to the loaders, clip names, language tables), referenced by the overlay's own code. Index: 0 GAME (1-byte payload, BSS only), 1 VIEW, 2 SELECT, 3 SELECT2P, 4 ENDING, 5 ADVER. Full map: `decomp/overlays.md`. The stage `ST_<CODE>.DFS` entry 0 and the slot overlay are the same `DBI_` family loaded at 0x801e1828 / 0x801da7f0.

**Unpacker:** `tools/formats/dbi_unpack.py <FILE.DBI> [--json]` parses the header and enumerates the name table **structure-only** — it never reads or emits the bulk payload (redaction, `.claude/CLAUDE.md`). Output gives each name its table index and file offset.

Name-table contents:

- `SELECT.DBI` — per-character select-screen textures, named `<Char>m.tim` (one `.tim` per roster slot).
- `VIEW.DBI` — the full reaction / camera "view" clip set, **182 records** across the 5 language sections plus a shared glyph block and trailing `printf` format strings. Its layout follows.

Other DBI files: `ADVER.DBI` (advertise/attract mode), `ENDING.DBI`, `SELECT2P.DBI` (2-player select), `GAME.DBI` (13 bytes: header with copy size 1 and zero size `0x13a547`, a one-byte payload: an overlay that is almost all BSS).

### `VIEW.DBI` clip set

The table is **5 language sections** (the English section first, then French / German / Italian / Spanish), a shared single-letter **glyph block** (`ZZZ`, `ZZ`, `Z`, `Y` … `A` — the bitmap-font glyph names, indices 37–64), and four trailing format strings (`%2d`, `%2d`, `%s`, `---`). The **English section is the canonical clip-index order**: indices 0–36 are the reaction/state clips (`FEVER2`=0 … `FINISH1`=36), 37–64 the glyph block, 65 `NEUTRAL`. The full idx → name → semantic-state table is in `Animations.md` "Clip names".

The EXE's tables carry VIEW indices (e.g. the win-pose table `0x80054f90`, `mechanics/Enthusiasm.md`); the VIEW index is not the e1 clip index (`Animations.md`).

Reaction ids and VIEW indices are two distinct id spaces. The "reaction ids" (`0xf`/15 combo, `0x15`/21 "More rhythm!", `0x16`/22 attack-turn, `0x17`/23 win, `0x32`/50 high-score; pending slot `0x8006849a`, dispatch `0x80035060`) are the **announcer / voice-cue** id space — they are **not** VIEW clip indices (id `0x17`=23 would be `SOLO_16_A`, not a win clip). The body-animation VIEW clip for each state is selected separately by the per-player animation state machine via its own clip-index tables (e.g. the win-pose table `0x80054f90`). The mapping is **by semantic state, not by shared numeric id**.

## `DFS_` container

Magic `DFS_` (`44 46 53 5f`), then a flat offset/size directory of sub-resources:

```
0x00  char[4]  "DFS_"
0x04  u32      entry_count
0x08  entry[entry_count]:
        u32  offset   (from start of file)
        u32  size     (bytes)
0x08 + entry_count*8 … EOF   packed sub-resource payloads
```

The `entry_count` field is 1 for `ASCIFONT.DFS`, 2 for `DAN_VIEW.DFS`, 7 for `G_COMM_*.DFS`. All 416 `*.DFS` on the disc parse, every directory is in-bounds, and the last entry's `offset + size` equals the file size exactly (no trailing data; the first entry's offset always equals `0x08 + entry_count*8`). Entries start on 4-byte boundaries: an entry whose size is not a multiple of 4 is followed by 1–3 zero bytes..

Each sub-resource is itself one of a small set of typed blobs, identified by its leading bytes (266 entries carry none of these leading words: sprite / animation data, see the other format docs):

| Leading 4 bytes | Type | Count | Meaning |
|---|---|---|---|
| `10 00 00 00` | **TIM** | 1867 | Standard PS1 TIM image (4/8/16/24-bpp, optional CLUT). The images. |
| `70 42 41 56` (`pBAV`) | **VAB** | none at top level | PS1 VAB sound bank (`VABp` little-endian) — patch headers + SPU-ADPCM `VAG` samples. The sounds. Decoded in the SPU's integers: `s = ((s16)(nibble << 12) >> shift) + ((old * f0 + older * f1 + 32) >> 6)`, clamped to s16, filters {0,0} {60,0} {115,-52} {98,-55} {122,-60}, shifts 13..15 as 9 (psx-spx; engine `format/formats.c`). No DFS sub-entry starts with `pBAV`: the VABs are nested inside the SEDT entries (next row). |
| `53 45 44 54` (`SEDT`) | **SEDT** | 632 entries in 352 files | a bank archive: `n = count/3` banks as VAB headers, VAB bodies and cue tables (`mechanics/Cues.md`); the VABs live inside it |
| `44 42 49 5f` (`DBI_`) | **DBI_** | 340 | Nested name-index container — same format as the standalone `DBI_` files (see above); decode with `tools/formats/dbi_unpack.py`. |

(`.STR` / `.XA` streaming video+audio are separate top-level files, not inside `DFS_`.)

### The TIM's flags word

A TIM's flags word (the u32 after the `10 00 00 00` magic) is the standard one:

| bits | meaning |
|---|---|
| 0..1 | pixel mode: 0 = 4bpp, 1 = 8bpp, 2 = 16bpp direct, 3 = 24bpp |
| 3 (`0x8`) | a **CLUT block is present** |

The disc's own TIMs use **`0x08`** (a CLUT, **4bpp**: the dancers' body atlases, most stage pages) and **`0x09`** (60 on the E/shared trees: a **256x1 CLUT, 8bpp**). `image_w` in the header counts 16-bit words, so an 8bpp image is `image_w * 2` texels wide. The 0x09 TIMs: `TITLE.DFS` entries 0 and 1 (the two 256x256 halves of the 512-wide title), `MODESEL.DFS` and `OPTION.DFS` entry 1 (the menu label sheet, 128x82), and the first entry of each `PLAYER1E` and `PLAYER3E` file (28 each; a 158..202 x 80 page, 79..101 words wide).

A 16bpp TIM has no CLUT; the `0x09` TIMs all carry a 256-entry CLUT, and as 8bpp `TITLE.DFS` 0/1 decode to the title picture and `MODESEL.DFS` 1 to the menu's label sheet (128x256 words with a 256-entry CLUT is a 256x256 8bpp image; two of them are the 512-wide screen). `tim_parse` sets `pmode = flags & 3`.

## `BPE_` compressed container

The disc's `*.BPE` files (`ENDING.BPE`, `M_LOGO.BPE`, `SELECT_*.BPE`, `ST_SEL.BPE`) are byte-pair-compressed wrappers around a normal `DFS_` archive. Layout:

```
0x00  char[4]  "BPE_"           magic (42 50 45 5f; the EXE compares the word with 0x5f455042)
0x04  u32(BE)  total_file_size  big-endian; equals the on-disc length exactly (ENDING.BPE = 0x00039607 = 235015)
0x08  …        Philip Gage byte-pair-encoding stream (textbook 1994 algorithm, block-structured, no magic)
```

The payload is **stock Gage BPE**; the decoder starts at `0x08`, after the 8-byte `BPE_`+size header. Each block: a pair table (`count` control byte; `count>127` skips a literal range, else reads `count+1` pairs `{left, right}`, `left[c]==c` marks a literal), then `size = 256*getc + getc`, then a stack-based expand (`c==left[c]` → emit literal, else push `right` then `left`). Checked end to end on `ENDING.BPE`: decompresses 235015 → 454280 bytes, a clean `DFS_` of **18 TIMs** (`10 00 00 00`), directory in-bounds. The codec routine lives in `SCES_013.13`; the magic compare is the `is_bpe` helper at vaddr `0x8001e824` (`lui 0x5f45` / `ori 0x5042`), one of a run of `is_<ext>` helpers alongside `is_dfs` at `0x8001e7f4`.

**CLUT for BPE assets is in-band** — `ENDING` and `M_LOGO` decompress to TIMs only; `SELECT_*` and `ST_SEL` also hold one `SEDT` entry. The TIMs carry their own palettes.

Reference decoder: `tools/formats/bpe_decode.py FILE.BPE [out.dfs]` (it emits the decompressed `DFS_`, which is asset content: write it only into `proprietary/`). All four `.BPE` files on the E disc (`ENDING`, `M_LOGO`, `SELECT_E`, `ST_SEL`) expand (ENDING to 454280 bytes); the engine opens a `.BPE` as the `DFS_` it wraps (`bust_assets_archive`, `engine/tests/test_bpe.c`).

## Asset path table in the EXE

The executable embeds a table of asset paths (backslash-separated, e.g. `bin1\select.dbi`, `DFS1\JOCYUS_E.DFS`, `PLAYER3S\P_HIROB3.DFS`, `ascifont.tim`). This is the load manifest mapping logical assets to on-disc files and is the authoritative cross-reference between the EXE and the data tree.

## Multilingual UI string table

A contiguous UI string block sits near file offset `0xed8`–`0x2830` in the EXE. English and localized variants are stored adjacently (e.g. `SCORE DANSE` / `DANCE SCORE`, `COMBI TOTAL` / `FINISH COMBO`, `STARTSTUFE WÄHLEN` / `SELECT START LEVEL`). Gameplay-relevant strings and their file offsets:

| Offset | String | Relevance |
|--------|--------|-----------|
| 0xee8 | `INPUT MISS` | miss feedback |
| 0xefc | `MISS` | miss feedback |
| 0x230c | `LEVEL` | enthusiasm/level label |
| 0x236c | `REST BEATS` | beat/timing label (see `Timing.md`) |
| 0x23b8 | `LEVEL UP!` | level transition |
| 0x23fc | `MAX LEVEL!` | level cap (level 7) |
| 0x24ec | `SELECT START LEVEL` | practice-mode start level |
| 0x2570 | `DANCE SCORE` | scoring (see `Scoring.md`) |
| 0x25b0 | `DANCE RATE` | scoring rate/percentage |
| 0x25e0 | `COMBI TOTAL` / 0x25fc `FINISH COMBO` | combo total |
| 0x264c | `TOTAL SCORE` | end-of-round total |
| 0x2830 | `STAGE` | stage label |
