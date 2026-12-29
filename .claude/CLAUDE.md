# CLAUDE.md

## The project

OpenGroove: an open-source engine for **Bust a Groove** (PlayStation, 1998) that plays the game from the player's own disc, plus the reverse engineering it rests on. Four parts, each with a README:

- `engine/`: the engine, C11 + SDL3, with its Lua content (`engine/scripts/`) and test suite.
- Documentation in two places. `.claude/docs/` (for an LLM working on the repo) is the research record: how the game works (formats, mechanics, rendering, the original's code) and how the engine is built (`.claude/docs/engine/`), with the data behind each fact; index `.claude/docs/README.md`. `docs/` holds the documentation for people: `docs/manual/`, the engine's, index `docs/manual/README.md`.
- `decomp/`: a readable C reconstruction of the original executable and overlays, at the original's addresses; the reference the engine's behaviour is checked against.
- `tools/`: research and maintenance tools (Python, pcsx-redux Lua, shell).

Branches: `main` is the game (the software, OpenGL and Vulkan renderers, shader effects, light models, controllers, editions, languages, the Android and iOS ports; Vulkan is built in, `make VULKAN=0` leaves it out). Other work goes on a short-lived branch off `main`, merged back and deleted when done: `feature/<name>`, `bugfix/<name>`, or `platform/<name>` (a new platform, or one platform's own work).

## Redaction (critical)

The repository holds structure, addresses, reconstructed logic and code, never game data. Everything taken from a disc (images, RAM dumps, unpacked containers, decoded media, raw decompiler output, `*.bin`, `decoded_*.json`) lives under the git-ignored `proprietary/`; never `git add` from there, never quote asset content in code, docs or commits. One exception: the README's few screenshots, in `docs/images/`; a new one is the maintainer's call. No dancer, stage or song name anywhere in git: use the disc's dancer codes (FRIE, KAPO, HEAT, …); names come from the disc or a mod's data at run time. `.github/scripts/check_redaction.sh` must pass.

## The engine

- Build: `cd engine && make` (a job a processor on its own; the game and its tools, not the tests' binaries: `make tests`, `make build/test_test_NAME`; SDL3 and Vulkan; `VULKAN=0` without the Vulkan headers); `cmake -B build && cmake --build build` also works.
- Tests: `BUST_BATTLE_RAM=../proprietary/re/SCES01313_battle_ram.bin make test DISC=<disc tree>` (about a minute: the tests run side by side; `make test-nodata` without data; a failure's log in `engine/build/test-run/NAME/log`). `.claude/docs/engine/TESTING.md` covers the suite, automation (`--auto`), tracing and the debug console.
- Android installs: `ANDROID_SERIAL=<serial> engine/ports/android/install.sh`, never a bare `adb install`: without `--user` it installs for every user on the device, clone and work profiles too.
- Automated runs: `SDL_AUDIODRIVER=dummy`, scratch `XDG_*` directories, a `timeout`. Compare frames by numbers (`--shot` PNGs read as data), not by looking at them.
- Behaviour comes from `.claude/docs/` and `decomp/`, never guessed. The original's behaviour is the default; enhancements are settings. Port against an oracle: the frozen battle RAM (FRIE against FRIE on stage 2; `tests/test_camera_oracle.c` and `test_chart_oracle.c` show the pattern), the executable's own tables, recordings of the real game (`tools/trace/battle_dump.lua` and the `*_replay` tests).
- Dancer- and stage-specific behaviour lives in the Lua content (`.claude/docs/engine/CONTENT.md`), not in C. Menus go through the one list component (`.claude/docs/engine/MENUS.md`).
- Portable C11: no third-party library beyond SDL3, the vendored Lua and glslang (the Vulkan back end's shader compiler, fetched and built by the build: `engine/glslang.cmake`); ask before adding any. The platforms' own development kits (the Android SDK and NDK, AndroidX / Jetpack, Apple's frameworks) are part of a port, not dependencies. Every file format and save goes through the little-endian accessors `rd16/rd32/wr16/wr32` (`engine/src/util/bust_a_groove.h`), never a cast of a byte buffer.
- Tabs for indentation in C, Lua and shell. Comments explain what and why; no narration, no dates.

## Optimization

Budgets for the engine with the original assets (no mods, no custom shaders). Past one of them something is wasted or leaking: find it. Numbers and mechanisms live in `.claude/docs/engine/RESOURCES.md`.

- **The machine's own hardware:** a port to a console, a handheld or weak hardware uses that machine to the full: its graphics chip for the transform, the lighting and the depth as well as the pixels, its vector unit, its other processors, its sound and movie decoders. A job the engine does in software where the machine has hardware for it is a finding, as a CPU-bound frame is. Through the machine's open-source SDK or libraries where they exist; our own code where there are none, or where ours measures faster. A port's document lists what does each job (`.claude/docs/engine/PSP.md` "The machine's hardware").
- **CPU:** the GPU does the rendering work. Keep on the CPU only what must be there or what it does better than the GPU; move per-vertex, per-face and per-pixel work off it.
- **GPU:** the game is low-poly 1998 content. At its native settings (the PS1 preset) a frame should cost about what the console's did, plus what the port adds (Lua); a higher resolution or colour depth should run as fast as the hardware allows. A frame bound by the CPU on a GPU back end is a finding.
- **Memory (RAM + VRAM):** under 100 MB for what the engine itself holds while it plays the original game, at any resolution; packing a disc and mods are outside this budget. Over 50 MB is already suspect. The graphics driver's own share (its mapped libraries, its heap) is not counted, unless the engine's calls are what inflate it.
- **Storage:** a load takes under 1 s (a CD was far slower than any SD card). Read an asset, or a round's group of them, in one sequential read off the main thread, not in many small reads (each read has a fixed cost); stream only what is too large to hold (a song). Write only settings, saves and graphics caches, and seldom. A pack of the original assets stays under 500 MB.

A benchmark reports all four beside the resolution: CPU use, GPU use, memory (RAM and VRAM) and storage reads and writes. Identical pixels before and after, unless the change is meant to alter them.

## Documentation

- `.claude/docs/` holds established information only, organised by topic: what is true now, with its data (addresses, layouts, values, the test or tool that checks it). Facts carry no tag; something inferred says "Inferred:" with its basis; guesses stay out. No dates, no history, no record of who decided what, no to-do lists.
- Update the right document in the same change as the code or the finding; rewrite in place when a fact changes. A new document goes into `.claude/docs/README.md`.
- `docs/manual/` describes the engine as it is, for people: straight and technical, the architecture in detail, no logs of runs or measurements, no narration, anecdotes or history, few em-dashes. It cites `.claude/docs/` for the evidence instead of repeating it. A change to the engine's design updates both.
- Working notes (session logs, captures, corrections, open questions, hypotheses) go to untracked local files: `docs/local/`, or a checkout's `CLAUDE.local.md`. Nothing there is published.
- `tools/dev/check_doc_links.py` must pass: every referenced document and every quoted heading (`.claude/docs/engine/MENUS.md "SAVES"`) resolves.

## The original binary

PAL `SCES_013.13`: a PS-X EXE loaded at `0x80010000`; file offset = address − `0x80010000` + `0x800`. Disassemble with radare2 (`-a mips -b 32 -m 0x80010000`, little-endian); names follow radare2 (`fcn.80039b74`) or `decomp/symbols/`. The NTSC-U and Japanese builds map onto PAL's addresses through `decomp/map_*/`. Dynamic analysis uses pcsx-redux with the `tools/trace/` scripts, headless (`.claude/docs/PcsxRedux.md`); prefer RAM and GTE reads at a vsync over breakpoints. Research and model extraction use the English (`E`) disc trees; the engine runs all five European languages.

## Commits

Title, optional short description, then a `Changes:` list of grouped bullets (`CONTRIBUTING.md`). Commit by path; never from `proprietary/`.
