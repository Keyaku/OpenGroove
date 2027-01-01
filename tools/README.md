# Tools

Python, Lua and shell tools for taking the game apart, checking the findings in `docs/` against the real game, and maintaining the engine. They are research and maintenance tools: the engine itself (`engine/`) needs none of them to build or run.

Everything that reads the game writes its output under `proprietary/`, which git ignores. The repository never holds data taken from the disc, and no tool should be pointed at a directory inside the tracked tree for its output.

## Setup

```sh
tools/setup-venv.sh                   # once: a .venv with Pillow, numpy and trimesh
.venv/bin/python tools/<path>.py --help
```

Some tools need programs installed separately: [tesseract](https://github.com/tesseract-ocr/tesseract) (the OCR tools in `text/`), [radare2](https://rada.re) (`editions/exe_map.py`), [pcsx-redux](https://github.com/grumpycoders/pcsx-redux) (the scripts in `trace/`), [ffmpeg](https://ffmpeg.org) (`formats/str_check.py`) and [Ghidra](https://ghidra-sre.org) (through `decomp/psx_exe_to_elf.py`). A few tools take positional arguments only; their usage is at the top of the file.

The source binary throughout is the PAL executable `SCES_013.13`: a PS-X EXE loaded at `0x80010000`, file offset = address − `0x80010000` + `0x800`. Research and extraction use the English (`E`) disc trees.

## Layout

| Directory | What it holds |
|---|---|
| `extract_character.py`, `extract_stage.py` | The front doors: one dancer or one stage from the disc to glTF models, textures and sounds. |
| `formats/` | The disc's containers and media: disc images, `DFS_` / `DBI_` / `BPE_` files, TIM pictures, VAB sounds, CD-XA music, STR movies. |
| `mesh/` | The dancers' meshes and animations: the node directory, the walker stream, poses from RAM, props, Blender export. |
| `stage/` | The stages: mesh, animated sets, palette cycling, and the MIPS/GTE emulator that runs a stage overlay's own code (`emu_floor.py`). |
| `overlay/` | Running a menu overlay's draw code on a RAM dump of the real game, to read the screens' layouts and GPU packets. |
| `trace/` | pcsx-redux Lua scripts that boot the disc, play scripted input and dump RAM, VRAM and GTE state; helpers that read the dumps. |
| `ref/` | Reference dumps the engine's differential tests compare against (`engine/tests/test_ref_*.c`). |
| `editions/` | Mapping the PAL build onto the NTSC-U and Japanese builds: address maps, the engine's translation tables, the art that differs. |
| `decomp/` | Support for the C reconstruction in `decomp/`: ELF wrappers for Ghidra and radare2, symbol application and checks. |
| `text/` | The disc's words and lettering: OCR of the label art and song titles, font matching, the translation template. |
| `platform/` | `run.sh`: builds the game for a platform (this computer, the Flatpak, Android, the PSP) and launches it there; each computer's settings in `local/` (`platform/README.md`). |
| `dev/` | Engine and repository maintenance: the debug console client, the frozen build, the controller icons, doc checks. |

## Getting data out of a disc

| Task | Command |
|---|---|
| A disc tree from an image (`.cue`, raw `.bin`, cooked `.iso`) | `formats/disc_image.py [--lang LETTERS\|all] IMAGE OUT_DIR` |
| The CD-XA music and STR movies as raw 2352-byte sectors | `formats/xa_raw_extract.py IMAGE.bin --out DIR/XA` (`--subdir STR --prefix ""` for the movies) |
| A container's structure, no payload | `formats/dfs_describe.py FILE.DFS`, `formats/dbi_unpack.py FILE.DBI [--json]` |
| A `BPE_` file as the `DFS_` it wraps | `formats/bpe_decode.py FILE.BPE [OUT.dfs]` |
| `DFS_` contents: TIM to PNG, VAB to WAV | `formats/dfs_unpack.py FILE.DFS -o OUT_DIR` |
| The 40 songs and the movies' sound as WAV | `formats/export_audio.py ENGINE DISC OUT_DIR` |
| One dancer: skinned `.glb`, clips, textures, props, sounds | `extract_character.py CODE` (or `--all`); `--anims`, `--variant {A,B,both}`, `--obj`, `--blend`, `--disc` |
| One stage: mesh, baked texture atlases, animated sets, sounds | `extract_stage.py CODE` (or `--all`); `--disc` |
| A mode overlay's code payload | `decomp/dbi_overlay.py FILE.DBI OUT.bin` |

`extract_character.py FRIE` is a quick end-to-end check: it writes the body `.glb`, the texture atlases and the sounds under `proprietary/re/FRIE/char/`. The engine has its own disc reader and packer (`engine/build/bustpack`, `.claude/docs/engine/DISTRIBUTION.md`); these tools exist for research and for exporting models to other software.

## Checking findings against the real game

The method is described in `.claude/docs/PcsxRedux.md`. In short: a `trace/` script boots the disc in pcsx-redux, drives it with scripted pad input and dumps RAM (and VRAM or GTE registers) at chosen frames; the Python tools then read those dumps.

- `trace/battle_dump.lua` records a battle frame by frame (the source of the engine's `*_replay` tests); `trace/dump_split.py` cuts a recording into another region layout.
- `trace/fe_probe.lua` reaches any front-end screen and dumps it; `overlay/ot_packets.py RAM START` then prints that frame's GPU packets in draw order.
- `trace/dancer_probe.lua`, `pair_probe.lua`, `select_probe.lua`, `select_intro_probe.lua`, `select2p_dump.lua`, `select2p_probe.lua`, `robo_probe.lua`, `battle_vram_probe.lua`, `light_probe.lua`, `light_trace.lua`, `gte_dump.lua`: focused probes, each described at the top of its file.
- `overlay/overlay_draw_emu.py` runs an overlay's draw functions on a RAM dump in the emulator; `layout_dump.py`, `adver_menu_layout.py`, `option_layout.py`, `select_frame.py`, `select_offsets.py` and `fe_compare.py` build on it.
- `stage/emu_floor.py` runs a stage overlay's set-up and per-frame code; `stage_params.py`, `stage_clear_colours.py` and `frame_prim_scan.py` read what it produces. `floor_packets.py`, `match_stage_packets.py` and `ot_order_check.py` compare the engine's stage polygons with the real game's packets.
- `mesh/pose_from_ram.py` and `mesh/read_pool_clut.py` read a dancer's pose and primitive pool from a RAM dump; `trace/gte_locate.py` and `trace/light_model.py` check the GTE's light arithmetic.
- `dev/verify_render_claims.py` and `dev/verify_overlay_claims.py` re-read the numbers that `.claude/docs/Rendering.md`, `.claude/docs/mechanics/Prompts.md` and the overlay notes state, from the disc and the frozen battle RAM.

The frozen battle RAM `proprietary/re/SCES01313_battle_ram.bin` (FRIE against FRIE on stage 2) is the oracle most of these default to.

## Other editions

- `editions/exe_map.py PAL OTHER OUT [PREFIX]` matches the PAL executable's (or an overlay's, `FILE@0xBASE`) functions, globals and data to another build; it needs radare2.
- `editions/gen_region_map.py` and `editions/gen_ovl_map.py` generate the engine's address translation tables (`engine/src/game/region_map*.c`, `region_ovl_ja.c`) from that map and the hand-placed anchors in `decomp/map_*/`.
- `editions/find_counterpart.py` proposes a counterpart for a PAL address the map lacks; `editions/port_decomp.py` copies `decomp/` with every address translated; `editions/art_diff.py` renders the art that differs between two editions.

## The disc's words and lettering

- `text/labels_ocr.py` checks the engine's label table (`engine/scripts/data/labels.bdat`) against the disc's art; `text/labels_ocr_lang.py` reads the other languages' label art. Both need the sheets written by `engine/build/labeldump`.
- `text/song_titles_ocr.py --content DIR` reads the song titles off the BGM TEST labels into a local mod (default `proprietary/mods/disc-names`). The disc holds the titles only as pictures, so this is how the engine gets them as text; the repository carries none.
- `text/font_match.py` scores candidate open fonts against the disc's lettering (`.claude/docs/engine/FONTS.md`); `text/font_fit_glyphs.py` writes the metrics of a hand-edited menu font sheet.
- `text/tr_template.py` regenerates `engine/scripts/lang/template.txt`, the list of the engine's translatable strings.

## Maintenance

- `dev/c_braces.py`, `dev/c_east_const.py` and `dev/c_includes.py` put a C file's control bodies in braces, its `const` right of the type and its includes in their groups (`CONTRIBUTING.md`), changing nothing else; `--check` lists the files that would change.
- `dev/bustctl.py` talks to a running build's debug console over its control socket (`--console` or `BUST_CONSOLE`; `.claude/docs/engine/TESTING.md`).
- `dev/winrt_check.py [DIR]` compares the Windows Runtime interfaces declared in `engine/src/net/winrt_bt.h` with Microsoft's windows-rs, fetched into DIR (`.claude/docs/engine/NETPLAY.md` "Bluetooth").
- `dev/build-frozen.sh` builds a snapshot of the working tree under `dist/`, to test while the sources keep changing.
- `dev/controller_icons.py` rebuilds the engine's controller icons from Kenney's Input Prompts pack (CC0; the result is committed under `engine/scripts/assets/icons/`).
- `dev/check_doc_links.py` checks that every reference to a document, and every quoted heading, resolves.
- `dev/fuzz/fuzz.sh READER [SECONDS] [SEEDS]` fuzzes one reader of the files a mod brings (PNG, JPEG, FLAC, DEFLATE, bdat, glTF, fonts, ZIP) with clang's libFuzzer under AddressSanitizer and UBSan (`dev/fuzz/fuzz_parsers.c`); the inputs it finds stay in `$TMPDIR/fuzz-parsers-READER/`.
- `dev/ui_diff.py` compares two UI records (`bust_a_groove --ui-dump`) node by node, matched by key: what moved, resized, or changed font, words or size rule.
- `decomp/decomp_clean.py` applies `decomp/symbols/*.tsv` to raw Ghidra output; `decomp/symbols_check.py` reports an address with two names or a name on two addresses; `decomp/rea_ingest.py` splits a saved batch decompilation into one file per function; `decomp/psx_exe_to_elf.py` and `decomp/psx_blob_to_elf.py` wrap the executable or an overlay as an ELF for Ghidra and radare2.
- `ref/anim_ref.py`, `ref/mesh_ref.py` and `ref/sfx_ref.py` write the reference dumps of the engine's `test_ref_anim`, `test_ref_mesh` and `test_ref_sfx`.
- `formats/audio_dedup.py` finds near-duplicate recordings across the sound banks; `formats/str_check.py` compares the engine's movie frames with ffmpeg's; `formats/xa_tick_fit.py` fits the tick a chart was written for against its song; `formats/xa_tempo.py` measures a song's tempo and first beat (the menus' `song_beats.bdat`).
- `mesh/make_blend.py` builds an alpha-correct Blender file from an extracted OBJ.
