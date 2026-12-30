# The engine

`bust_a_groove` is a from-scratch reimplementation of the Bust a Groove engine in C11. It reads the game from the player's own disc and plays it: the dancers, stages, music, rules, menus and movies, with PC settings on top. Nothing is copied from the original executable; the behaviour is rebuilt from the reverse engineering in `.claude/docs/`.

The original's behaviour is the default. Everything the original could not do (higher resolutions, widescreen, other projections, GPU renderers, remapping, save slots, mods) is a setting.

## Requirements

- A C11 compiler (GCC or Clang) and [SDL3](https://libsdl.org). For the Vulkan renderer, its headers and [glslang](https://github.com/KhronosGroup/glslang), which the build fetches and builds once (CMake, a C++17 compiler, Python 3; `make VULKAN=0` leaves both out). No other library: Lua 5.4, Monocypher (netplay's encryption), Nayuki's QR Code generator (a friend link's QR code), rcheevos (RetroAchievements) and miniupnpc (the router's port forwarding) are vendored in `third_party/`, and the PNG, FLAC, font, glTF and archive readers are the engine's own.
- The game: a dump of the PAL (`SCES_013.13`) or NTSC-U (`SCUS_942.63`) disc, as a `.cue`/`.bin` pair, a cooked `.iso` or an extracted disc tree. The Japanese first edition (`SLPS_012.32`) also runs. The engine also starts without a disc, with stand-in art and the engine's own content.
- Optional, fetched by the build: three open fonts (SIL Open Font License) used where the disc's lettering is missing. Offline, the build goes on without them.

## Building and running

```sh
cd engine
make                                      # or: cmake -B build && cmake --build build
./build/bust_a_groove --disc "Bust a Groove.cue"
```

The first run with an image extracts it once into the engine's data directory and remembers it; later runs need no `--disc`. A disc tree is the directory holding `BIN1/`, `DFS1/`, `PLAYER1E/`, `PLAYER2/`, `STAGEE/`, `XA/` and `STR/`; its `XA/` and `STR/` files must be the raw 2352-byte sectors (`tools/formats/xa_raw_extract.py` makes them from a `.bin`), since the ISO view's 2048-byte files play the music 1.125 times too fast.

`make` builds the game and its tools against the system's SDL3 (`VULKAN=0` leaves the Vulkan back end out); `make tests` builds the test binaries, `make pack` builds `bustpack` alone (the asset pack tool), and `make DEBUGD=1` builds the debuggable variant. [Building](../docs/manual/building.md) has the other targets and options, and the Android and iOS builds.

A bare path on the command line is the disc, and an unknown flag prints the usage. [Running](../docs/manual/running.md) lists the options and the `BUST_*` variables.

## Tests

```sh
BUST_BATTLE_RAM=../proprietary/re/SCES01313_battle_ram.bin make test DISC=<disc tree>
```

Unit tests of the decoders and rules, differential tests against the Python extractors (`tools/ref/`), oracle tests against the frozen battle RAM and frame-by-frame replays of recordings of the real game. A test that needs data it does not have says so and skips. [Testing](../docs/manual/testing.md) describes them, the automation scripts and the debug console.

## Source layout

| Directory | What it holds |
|---|---|
| `src/format/` | The disc: the image and ISO 9660 readers, the `DFS_` / `DBI_` / `BPE_` containers, TIM, VAB, CD-XA and STR decoding, the edition's asset lookup. |
| `src/model/` | The dancers and stages as models: meshes, the animation clip codec, poses, glTF import. |
| `src/game/` | The rules: the beat clock and charts, the matcher, scoring, enthusiasm, the computer opponent, the ladder, the front end's logic, the editions' address maps. |
| `src/gfx/` | The renderers: the software rasteriser (the console's look, pixel for pixel), the OpenGL 3.3 / ES 3.0 / ES 2.0 back end, and the Vulkan 1.3 back end (built in; `make VULKAN=0` leaves it out). |
| `src/app/` | The program: the main loop, the screens and menus, the HUD, settings, save slots, audio mixing, input and controller icons. |
| `src/script/` | The content runtime: Lua, the data files (`.bdat`), the registries the engine reads them into, automation. |
| `src/extract/` | The extractor that turns the disc into content. |
| `src/emu/` | A MIPS R3000A interpreter that runs the game's own overlay code once, at extraction time, to read tables the code builds. |
| `src/pack/` | The asset pack (`.bustpak`), PNG, JPEG and FLAC codecs, the zip reader. |
| `src/platform/` | SDL3: the window, audio, input, timing, the debug socket. |
| `src/net/` | Netplay: sockets, sessions, finding the other player, port forwarding. |
| `src/cheevos/` | RetroAchievements. |
| `src/util/` | Shared primitives: little-endian accessors, logging, files. |
| `scripts/` | The engine's own content: data tables, menus, layouts, translations, stage and effect scripts, icons, automation scripts. Shipped beside the program. |
| `examples/` | An example mod, `rail_ride/`: a stage of its own with an authored chart (`.claude/docs/engine/MODDING.md`). |
| `tools/` | Programs built with the engine: `bustpack` (packs a disc into an asset pack), `labeldump` and `fontdump` (the disc's label sheets and fonts as PNGs, for research), `check_help` (fits the help texts), `upscaledump` (texture upscaling, for research), `lobby` (the netplay rendezvous server) and `setup` (the installer of a prepared package). |
| `ports/` | One folder a machine that is no desktop computer: `android/`, `ios/` and `psp/`, each with its build and, in `src/`, its own C ([Porting](../docs/manual/porting.md)). |
| `tests/` | The test suite. |
| `third_party/` | Lua 5.4, Monocypher 4.0.2, QR Code generator 1.8.0, miniupnpc 2.3.5, rcheevos. |

## Documentation

- [The manual](../docs/manual/README.md): how the engine is built and used, for people.
- [`.claude/docs/engine/`](../.claude/docs/engine/): the engine's research record, subsystem by subsystem, with the evidence.
- [`.claude/docs/`](../.claude/docs/README.md): the game itself (formats, mechanics, the original's code).
