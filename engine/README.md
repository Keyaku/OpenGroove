# The engine

`bust_a_groove` is a from-scratch reimplementation of the Bust a Groove engine in C11. It reads the game from the player's own disc and plays it: the dancers, stages, music, rules, menus and movies, with PC settings on top. Nothing is copied from the original executable; the behaviour is rebuilt from the reverse engineering in `docs/`.

The original's behaviour is the default. Everything the original could not do (higher resolutions, widescreen, other projections, OpenGL, remapping, save slots, mods) is a setting.

## Requirements

- A C11 compiler (GCC or Clang) and [SDL3](https://libsdl.org). For the Vulkan renderer, its headers and [glslang](https://github.com/KhronosGroup/glslang), which the build fetches and builds once (CMake, a C++17 compiler, Python 3; `make VULKAN=0` leaves both out). No other library: Lua 5.4, Monocypher (netplay's encryption), Nayuki's QR Code generator (a friend link's QR code) and miniupnpc (the router's port forwarding) are vendored in `third_party/`, and the PNG, FLAC, font, glTF and archive readers are the engine's own.
- The game: a dump of the PAL (`SCES_013.13`) or NTSC-U (`SCUS_942.63`) disc, as a `.cue`/`.bin` pair, a cooked `.iso` or an extracted disc tree. The Japanese first edition (`SLPS_012.32`) also runs. The engine also starts without a disc, with stand-in art and the engine's own content.
- Optional, fetched by the build: three open fonts (SIL Open Font License) used where the disc's lettering is missing. Offline, the build goes on without them.

## Building and running

```sh
cd engine
make                                      # or: cmake -B build && cmake --build build
./build/bust_a_groove --disc "Bust a Groove.cue"
```

The first run with an image extracts it once into the engine's data directory and remembers it; later runs need no `--disc`. A disc tree is the directory holding `BIN1/`, `DFS1/`, `PLAYER1E/`, `PLAYER2/`, `STAGEE/`, `XA/` and `STR/`; its `XA/` and `STR/` files must be the raw 2352-byte sectors (`tools/formats/xa_raw_extract.py` makes them from a `.bin`), since the ISO view's 2048-byte files play the music 1.125 times too fast.

`make` builds against the system's SDL3 with the Vulkan back end (`VULKAN=0` leaves it out: no Vulkan headers needed then); `make DEBUGD=1` builds the debuggable variant with the control socket (`tools/dev/bustctl.py`). `make` builds every binary: the game, its tools (`bustpack`, the asset pack tool: `.claude/docs/engine/DISTRIBUTION.md`) and the tests'; `make pack` builds `bustpack` alone.

## Command line

A bare path is taken as the disc; an unknown flag prints the usage.

| Flag | Meaning |
|---|---|
| `--disc PATH` | the disc: a dump (`.cue`, raw `.bin`, cooked `.iso`; extracted once to `<data dir>/discs/`) or a disc tree, PAL or NTSC-U (or `$BUST_DISC`, or a bare path; none given: the last one, `.claude/docs/engine/REGIONS.md` "A player's dump") |
| `--pack FILE` | the asset pack made by `bustpack` (or `$BUST_PACK`); replaces `--disc` for the game data (`engine/DISTRIBUTION.md`) |
| `--stage CODE` | the first round's stage and opponent (default `FRIE`); the ladder picks the rest |
| `--p1 CODE` | the human's dancer (default `FRIE`); `--p2` is accepted and ignored: the opponent is the stage's dancer |
| `--variant A\|B` | force the costume of both dancers (default: the ladder picks; a mirror match puts the opponent in B) |
| `--difficulty N` | 0 easy, 1 normal (default), 2 hard; also a row of the settings screen, saved per slot |
| `--battle` | skip the title and the selects and go straight into a round |
| `--lang N` | the disc's language for this run over the settings' (0 E, 1 F, 2 G, 3 I, 4 S; `.claude/docs/engine/LANGUAGES.md`) |
| `--preset P` | graphics preset: `original` (the console's look: 512×256, hard pixels, 15-bit dithered colour, 4:3), `enhanced` (the window's own resolution, filtered, the float projection) or `custom`; saved. `PERFORMANCE` (the original look on OpenGL) is chosen in the menu only |
| `--projection P` | `original`, `enhanced` (the float projection) or `perspective` for this run only: the settings file keeps its own projection and GRAPHICS TYPE unless they are changed in the menus during the run (`slots.c` `bust_slots_run_projection`, `tests/test_slots.c`); `--preset` and `--difficulty` are saved |
| `--camera C` | `original` (the stage's director, default) or `lookat` (a plain look-at camera) |
| `--cam EX,EY,EZ,TX,TY,TZ` | pin the camera (the stage's path does not move it); `0,752,4000,0,752,0` is the battle RAM's own |
| `--depth D` | `sort` (the original's painter's order) or `buffer` (a Z buffer); sets the setting |
| `--lighting L` | `original` (the GTE's vertex lighting on the dancers) or `off`; sets the setting |
| `--gl` | draw with the OpenGL 3.3 back end (SDL build; software is the default) |
| `--settings FILE` | read `settings.txt` and the save slots from FILE's directory; a file named `slotN` also selects slot N |
| `--pick-slot` | show the save-slot screen at start (otherwise the latest save loads; L on the main menu opens it) |
| `--auto FILE` | run an automation script (or `$BUST_AUTO`); exits 1 on a failed `expect` (`.claude/docs/engine/CONTENT.md`) |
| `--console` | open the debug control socket (`tools/dev/bustctl.py`; `.claude/docs/engine/TESTING.md`) |
| `--touch-sim` | play a touch device on the desktop: the left mouse button a finger, the keys ignored but Esc (back); `BUST_TOUCH_SIM=1` (`.claude/docs/engine/CONTROLLERS.md "Touch screens"`) |
| `--selftest` | check the debug controls and exit (no disc needed) |
| `--frames N` | exit after N frames |
| `--headless` | render without a window |
| `--shot FILE.png` | write a screenshot (of frame 0, or of `--shot-frame N`) |
| `--shot-frame N` | take the `--shot` on game frame N (one game frame per loop) |
| `--speed N\|max` | the game's speed from the start, as the console's `speed`: N game frames per wall-clock frame (1..16), `max` one per loop (`.claude/docs/engine/TESTING.md`) |
| `--cue-debug` | log every sound cue to stderr |
| `--tr-dump FILE` | at exit, write the port strings that were asked for without a translation (`KEY=` lines; `.claude/docs/engine/LANGUAGES.md`) |
| `--dview ID` | open the Dance View on dancer ID (with `--headless --shot` to check it) |
| `--credits` | open the credits directly |
| `--ending ID` | play dancer ID's ending movie and exit (needs `--disc`) |
| `--fx KIND` | start spark burst KIND (6..8) on player 0 at tick 500 (debug) |
| `--fmv NAME` | play the movie `STR/NAME.STR` (raw sectors); `--headless --frames N --shot F.png` dumps frame N; `--audio-wav F` writes its soundtrack |
| `--music N` | play song N (0..39), -1 for none; `--music N --music-wav F` writes song N to a WAV (nothing else is loaded) |
| `--xa-export DIR` | write the 40 songs (and a manifest) to `DIR/music/` as WAV, from the RAW XA files |


Environment variables (`BUST_*`) for tracing, logging and automation are listed in `.claude/docs/engine/TESTING.md`.

## Tests

```sh
BUST_BATTLE_RAM=../proprietary/re/SCES01313_battle_ram.bin make -j8 test DISC=<disc tree>
```

About 170 tests: unit tests of the decoders and rules, differential tests against the Python extractors (`tools/ref/`), oracle tests against the frozen battle RAM and frame-by-frame replays of recordings of the real game. A test that needs data it does not have says so and skips. `.claude/docs/engine/TESTING.md` describes them, the automation scripts and the debug console.

## Source layout

| Directory | What it holds |
|---|---|
| `src/format/` | The disc: the image and ISO 9660 readers, the `DFS_` / `DBI_` / `BPE_` containers, TIM, VAB, CD-XA and STR decoding, the edition's asset lookup. |
| `src/model/` | The dancers and stages as models: meshes, the animation clip codec, poses, glTF import. |
| `src/game/` | The rules: the beat clock and charts, the matcher, scoring, enthusiasm, the computer opponent, the ladder, the front end's logic, the editions' address maps. |
| `src/gfx/` | The renderers: the software rasteriser (the console's look, pixel for pixel) the OpenGL 3.3 / ES 3.0 / ES 2.0 back end, and the Vulkan 1.3 back end (built in; `make VULKAN=0` leaves it out). |
| `src/app/` | The program: the main loop, the screens and menus, the HUD, settings, save slots, audio mixing, input and controller icons. |
| `src/script/` | The content runtime: Lua, the data files (`.bdat`), the registries the engine reads them into, automation. |
| `src/extract/` | The extractor that turns the disc into content. |
| `src/emu/` | A MIPS R3000A interpreter that runs the game's own overlay code once, at extraction time, to read tables the code builds. |
| `src/pack/` | The asset pack (`.bustpak`), PNG, JPEG and FLAC codecs, the zip reader. |
| `src/platform/` | SDL3: the window, audio, input, timing, the debug socket. |
| `src/util/` | Shared primitives: little-endian accessors, logging, files. |
| `scripts/` | The engine's own content: data tables, menus, layouts, translations, stage and effect scripts, icons, automation scripts. Shipped beside the program. |
| `examples/` | An example mod, `rail_ride/`: a stage of its own with an authored chart (`.claude/docs/engine/MODDING.md`). |
| `tools/` | Programs built with the engine: `bustpack` (packs a disc into an asset pack), `labeldump` and `fontdump` (the disc's label sheets and fonts as PNGs, for research), `check_help` (fits the help texts). |
| `ports/` | One folder a machine that is no desktop computer: `android/`, `ios/` and `psp/`, each with its build and, in `src/`, its own C (`.claude/docs/engine/ANDROID.md`, `IOS.md`, `PSP.md`). |
| `tests/` | The test suite. |
| `third_party/` | Lua 5.4, Monocypher 4.0.2, QR Code generator 1.8.0, miniupnpc 2.3.5. |

## Documentation

The design and every subsystem are described in `.claude/docs/engine/`:

- `ARCHITECTURE.md`: the layers, the main loop, loading, the renderers, saving.
- `BATTLE.md`, `RULES.md`: the battle's rules and the rule tables taken from the disc.
- `STAGES.md`, `CONTENT.md`, `PORTABILITY.md`: what a stage is, the content system (data files, Lua, mods, custom dancers and stages), and running without the disc.
- `MENUS.md`, `SETTINGS.md`, `LAYOUT.md`: the front end, the settings, the screens' coordinates.
- `CONTROLLERS.md`: controllers, Steam Input, button icons, touch screens.
- `REGIONS.md`, `LANGUAGES.md`, `FONTS.md`: the editions, the five languages, the fonts.
- `TESTING.md`, `RESOURCES.md`, `DISTRIBUTION.md`: tests and debugging, resource use, builds and the asset pack.
- `SHADERS.md`: shader effects and light models.
- `VULKAN.md`: the Vulkan back end (built in; `make VULKAN=0` leaves it out).
- `ANDROID.md`, `IOS.md`: the mobile ports.

The game itself (formats, mechanics, the original's code) is documented in the rest of `docs/`; start at `.claude/docs/README.md`.
