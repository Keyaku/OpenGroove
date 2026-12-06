# decomp: the original's code, in readable C

This directory reconstructs the game's executable (`SCES_013.13`, the PAL release) and its code overlays, function by function, as readable C11. It is meant to be **read**: it documents exactly what the original does, so that the engine in `engine/` can do the same, and so that anyone can check a claim in `docs/` against the code it comes from. It is not built into anything.

Each function keeps the address it has in the executable, so it can be compared with the disassembly at any time. Global variables are accessed at their fixed addresses through small accessors, and the console's hardware (the GTE, the GPU, the BIOS) is declared in `psx.h` only so that the files can be syntax-checked.

## Reading it

- Files are named after the address range they cover and the topic: `b_8001be08_beat.c` holds the beat handler of the range starting at `0x8001be08`. The notes for each range (what the functions do, the data they use, the open points) are in `.claude/docs/decomp/<range>.md`, and `.claude/docs/decomp/Functions.md` indexes every function and table.
- Every function starts with `/* 0x8002xxxx name — what it does */`.
- `types.h` holds the structures shared across files; `psx.h` the hardware and the memory accessors (`MEM32(addr)` and friends).
- `overlay_*.c` reconstruct the code overlays the game loads per mode (menus, selects, credits, Dance View) and the parts common to the twelve stage overlays (`.claude/docs/decomp/overlays.md`).
- `render_build.c` reconstructs how a frame's primitives are built, end to end.

| Range | Files |
|---|---|
| `0x800156c4`–`0x8001ba88` | `a_800156c4_*.c`: the clip player, pose walkers, battle camera, geometry helpers, billboard effects |
| `0x8001be08`–`0x80022204` | `b_8001be08_*.c`: the modes, the chart builder, the dancer state machine, the beat handler, turns and AI, the text system |
| `0x80022958`–`0x80029eb4` | `c_80022958_*.c`: the move scorer, the battle HUD, the intro / end / pause state machines, the reaction queue, the scene graph |
| `0x80029fb0`–`0x8002f50c` | `d_80029fb0_*.c`: the pad sampler and matcher, the lights, the memory card, the draw walkers, the planar shadow |
| `0x8002f628`–`0x80035678` | `e_8002f628_*.c`: the primitive packers, the dancer controller, the practice HUD, frame set-up, sound effects |
| `0x8003586c`–`0x8003c8d4` | `f_8003586c_*.c`: sprites, picture tables, the stage draw, the loading screen, the scene loader, CD-XA |
| `0x8003ca3c`–… | `g_8003ca3c_*`: the music start (the rest of the range is the SDK's libraries) |

## Symbols

`symbols/*.tsv` name every function and global the reconstruction touches, one table per range (`address`, `name`, notes). The same names are used in the docs and in the engine's comments. `tools/decomp/symbols_check.py` reports an address with two names or a name used for two addresses.

## Editions

One tree holds two editions: PAL (`SCES_013.13`, the default) and NTSC-U (`SCUS_942.63`, compiled with `-DBUST_NTSC_U`). Where the NTSC-U code differs, the lines are in a block:

```c
#ifndef BUST_NTSC_U
	/* PAL */
#else
	/* NTSC-U */
#endif
```

Everything outside the blocks is the same in both. Each NTSC-U block carries `NTSC:` notes naming the difference; a block whose edge would fall inside a comment covers the whole comment, so a few header comments appear twice.

**Addresses are PAL's everywhere, in both branches.** The NTSC-U address of anything is PAL's run through the map in `map_ntsc/`: `functions.tsv` (each function `identical`, `relocated` or `changed`), `globals.tsv`, `data.tsv` and one table per mode overlay. The few things that exist only on NTSC-U are written as "NTSC-U address 0x…". `map_ja/` is the same map for the Japanese first edition (`SLPS_012.32`), which the reconstruction does not cover function by function; the differences are in `.claude/docs/decomp/japan.md`.

The maps are made by `tools/editions/exe_map.py` (with the hand-placed `anchors.tsv` and `ovl_anchors.tsv`), and the engine translates addresses through the same data (`engine/src/game/region_map*.c`, `.claude/docs/engine/REGIONS.md`). To read the C against the NTSC-U binary at its own addresses, `tools/editions/port_decomp.py` writes a translated copy of the tree.

## Checking

```sh
decomp/check.sh
```

compiles every file with `cc -std=c11 -fsyntax-only` as both editions. The files must stay warning-free.

## How a function is reconstructed

1. `tools/decomp/psx_exe_to_elf.py` (or `psx_blob_to_elf.py` for an overlay) wraps the binary as an ELF that Ghidra and radare2 open.
2. The raw decompilation is split into one file per function (`tools/decomp/rea_ingest.py`) and the known names are applied (`tools/decomp/decomp_clean.py`). Both write under `proprietary/`, since raw decompiler output is derived from the binary.
3. The function is rewritten by hand into the matching `decomp/<range>_<topic>.c`, checked against the disassembly wherever the decompiler is unreliable (delay slots, GTE loads and stores, jump tables).

Rules for a reconstructed function:

- Behaviour must match the binary. Where something cannot be established, the comment says it is not known; nothing is invented.
- Names say what a value is: no `iVarN`, `param_N` or `DAT_`. Raw offsets become structures or accessors; magic numbers become named constants once their meaning is known, with the raw value kept in a comment.
- `goto` becomes structured control flow where that is faithful, and stays where it is the only faithful form.
- Every global a file touches gets one accessor near the top, named for its role (`#define NAME MEM32(0x800xxxxx)`), and a row in `symbols/<range>.tsv`.
- Functions from other files are declared `extern` under their symbol-table name (`fn_<addr>` when unnamed).
- No asset content: tables of art, text or sound are described by address and shape, never copied. A small constant the logic needs may be written out.
- Tabs for indentation; `static` for file-local helpers.

A finding made while reconstructing goes into the matching note in `.claude/docs/decomp/` with the address it rests on.
