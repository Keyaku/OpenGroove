# Testing

How the engine is tested and debugged: the test suite and the data it reads, what the tests compare against, running one test, headless and automated runs, frame shots read as data, tracing, the debug console, and the checks CI runs. The full record, with the figures each oracle gave, is [TESTING.md](../../.claude/docs/engine/TESTING.md). Building the engine is in [building.md](building.md) and running it in [running.md](running.md).

## The test suite

Every `engine/tests/test_*.c` is one test program, one file per subsystem: decoders, rules, the front end, the renderers, the script runtime, mods, the platform layer. The Makefile builds each as `build/test_test_<name>` (the file name with a second `test_` prefix) and runs it with the disc tree as its only argument.

```sh
cd engine
make test DISC=<disc tree>            # every test, with the disc's data
make test-nodata                          # the tests that need no game data
BUST_BATTLE_RAM=../proprietary/re/SCES01313_battle_ram.bin make test DISC=<disc tree>
```

- `make test` builds the game's binary as well as the tests (a build break in `main.c` must fail the suite), then runs every test and fails when any does. The tests run side by side, a job per processor unless `-j` says otherwise, each in its own scratch directories with its log in `build/test-run/NAME/log`. The OpenGL test also runs under OpenGL ES 3.0 (`BUST_GLES=1`), ES 2.0 (`BUST_GLES=2`) and the lite pipeline (`BUST_GL_LITE=1`), and the Vulkan and GPU mesh tests once more with `BUST_VK_SHC=1`, which draws with the back end's own shaders compiled by the engine's shader compiler instead of the SPIR-V the build carries.
- `make test-nodata` runs every test that does not read the disc, its extracted content or the battle RAM. Each of them passes on a machine with no game data at all; this is what CI runs. The data-dependent tests are listed in `DATA_TESTS` in `engine/Makefile`.
- `DISC` is the disc tree: the directory holding `BIN1/`, `DFS1/`, `PLAYER1E/`, `PLAYER2/`, `PLAYER3E/`, `PLAYER4/`, `STAGEE/`, `XA/`, `STR/` and the boot file. Its `XA/` and `STR/` files must be the raw 2352-byte sectors: `tools/formats/xa_raw_extract.py` writes them from a `.bin`. With the cooked ISO's 2048-byte files the music tests fail or play 1.125 times too fast.
- A test that lacks its data skips and says so, or fails when the data it was given is wrong. A green run needs the data in place.

Optional data widens some oracles; each skips without it:

| Variable | Adds |
|---|---|
| `BUST_BATTLE_RAM` | the frozen battle RAM (below): the oracle tests |
| `BUST_NTSC_DISC=<tree>` | `test_region`'s NTSC-U checks |
| `BUST_CAMERA_RAMS=<ram.bin>:<ram.bin>...` | more frames for `test_camera_oracle` |
| `BUST_DOORS_RAM=<ram.bin>` | `test_stage_chain`'s swung door panels |
| `BUST_GLTF_DANCER`, `BUST_GLTF_SAMPLES` | a glTF export of a disc dancer, a directory of sample `.glb` models for `test_gltf_dancer` |

The GL tests (`test_gfx_gl`) need a context: they use SDL's off-screen video driver when there is no display.

### What the tests compare against

The original's behaviour is the default, so a test's expected values come from the original, not from the engine's own output. There are five kinds of oracle.

| Oracle | Examples | What it pins |
|---|---|---|
| The original's own tables, read from the executable | `test_content`, `test_data_check`, `test_ref_sfx` | the generated content against the disc's tables |
| Validated reference extractors | `test_ref_mesh`, `test_ref_anim` | the engine's mesh and clip loaders against the Python extractors in `tools/ref/`: positions within 0.5, everything else exactly |
| The frozen battle RAM, a live battle saved from the real game (stage 2, FRIE against FRIE) | `test_camera_oracle`, `test_chart_oracle`, `test_battle_oracle`, `test_place_oracle`, `test_light_oracle` | the camera's view matrix word for word, the chart and ladder state, placement, the light state |
| Recordings of the real game, one value set per frame, made with `tools/trace/battle_dump.lua` under pcsx-redux | the `test_*_replay` tests (one per stage's show, plus `test_light_replay`, `test_camera_replay`, `test_fx_replay`, `test_attack_replay`) and `test_play_oracle` | a stage script run one step from the previous frame's captured state must reproduce the next frame's; `test_play_oracle` replays a played round tick by tick against the real game's pad and random stream and compares both players' state, scores, clips and positions |
| Measurements of the engine's own behaviour on written inputs | `test_gltf_dancer`, `test_mod_stage`, `test_jpeg`, `test_ui_modes`, `test_framerate` | a written glTF rig against glTF skinning computed from the file; a decoder against libjpeg's output; layouts at sixteen window shapes |

A capture or dump is game data. It lives under the git-ignored `proprietary/` and a test that cannot find it skips.

The pattern for a new oracle test is `test_camera_oracle.c` or `test_chart_oracle.c`: load the dump, feed the engine the same inputs, compare numbers. See [Placement.md](../../.claude/docs/mechanics/Placement.md) for what the played-round replay compares.

### Running one test

Build and run the single binary with the disc tree as its argument.

```sh
cd engine
make build/test_test_mod_stage && ./build/test_test_mod_stage "<disc tree>"
make build/test_test_chart_oracle && BUST_BATTLE_RAM=../proprietary/re/SCES01313_battle_ram.bin ./build/test_test_chart_oracle "<disc tree>"
```

A data-free test takes an empty argument: `./build/test_test_gltf ""`. Some tests read further variables, named in the header comment of their `.c` file (`BUST_PLAY_DUMP`, `BUST_LIGHT_CAPTURES`, `BUST_KAPO_CAPTURE`, and so on). The CMake build runs the same tests through `ctest --test-dir build`, with `BUST_DISC` set to the disc tree for the data tests.

### Sanitizers

Build everything with the sanitizers, then run the suite. The flag file is rewritten and every object rebuilds, so run the first step alone.

```sh
CFLAGS="-std=c11 -D_POSIX_C_SOURCE=200809L -O1 -g -fsanitize=address,undefined" LDFLAGS="-fsanitize=address,undefined" make flags
make test DISC=<disc tree>
```

Most leaks it reports belong to the tests, which exit without freeing what they loaded, and to the graphics drivers. `ASAN_OPTIONS=detect_leaks=0` reports memory errors and undefined behaviour alone.

### Fuzzing

`tools/dev/fuzz/fuzz.sh READER [SECONDS] [SEEDS_DIR]` builds a libFuzzer target over one of the readers a mod's files go through (`png`, `jpeg`, `flac`, `deflate`, `bdat`, `gltf`, `font`, `zip`) with clang, AddressSanitizer and UBSan, and runs it from a few valid files of the format. An input that crashes it stays in `$TMPDIR/fuzz-parsers-READER/`; running the built binary on that file replays it.

### Profiling on the desktop

With `kernel.perf_event_paranoid` at 2 (user space only), `perf record -g` fails because it asks for kernel call chains. Ask for the user half only:

```sh
perf record --call-graph dwarf,16384 --user-callchains -e cycles:u -F 999 -- \
	./build/bust_a_groove --disc <disc tree> --battle --frames 700 --shot /tmp/x.png --shot-frame 699
perf report --children
```

Lua's inclusive time is the `lua_pcallk` row. Compare two builds with `--shot-frame N --shot X`, which runs one game frame per loop, so both do the same frames. `BUST_SCRIPT_PROF=1` logs the stage and effect scripts' cost per module and hook (calls, time and the longest call, bytes allocated per call and the most in one) when the run ends; the console's `prof` shows it during a run.

## Headless runs

Automated runs are quiet, bounded and isolated from the user's own settings.

- `SDL_AUDIODRIVER=dummy` mutes the run and lets it work on a machine with no sound device.
- `--headless` renders without a window. A window under test can use `SDL_VIDEODRIVER=offscreen` instead, or `dummy` as CI does.
- `XDG_CONFIG_HOME`, `XDG_DATA_HOME` and `XDG_STATE_HOME` point at scratch directories. A battle run saves the slots and settings, so a scratch configuration directory keeps the user's files out of it. A scratch data directory gives a clean profile and imported-disc list.
- `timeout N` bounds the run, and `--frames N` ends it after N frames (`--headless` alone runs one frame).
- `BUST_STRICT_DATA=1` makes a run whose game data is not as expected exit with status 3; without it the log holds `DATA PROBLEM:` lines and the run goes on.
- `BUST_RENDERER=gl|software|vulkan` forces a renderer for one run without changing the saved setting.

```sh
export XDG_CONFIG_HOME=$(mktemp -d) XDG_DATA_HOME=$(mktemp -d) XDG_STATE_HOME=$(mktemp -d)
SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen BUST_STRICT_DATA=1 timeout 120 \
	./build/bust_a_groove --disc <disc tree> --battle --stage FRIE --headless \
	--frames 700 --shot-frame 699 --shot /tmp/frame.png
```

`--disc` takes a disc tree, a dump (`.cue`, `.bin`, `.iso`) or `--pack FILE` a pack made by `bustpack`. The NTSC-U tree runs the same way.

## Frame shots as data

`--shot FILE.png --shot-frame N` is a capture: it runs exactly one game frame per loop, so frame N is game frame N whatever the draw rate, writes the picture and exits. `BUST_SHOT_SHOWN=<file>` beside `--shot` also writes what the software renderer shows (its layer's buffer). The automation's `shot(path)` writes the picture of the loop it is called in.

Compare shots by numbers: read the PNGs with a script and count pixels, take block means, measure a box or a correlation. A picture is never judged by eye in an automated check.

- Captures are not fully deterministic across runs: the same binary can give a different frame from one run to the next. Take two captures before calling a difference real.
- `state().draw.<group>` in an automation script is `{ x0, y0, x1, y1, cx, cy, n }` for each draw group drawn in the last frame (`stage`, `floor`, `shadow1` and `shadow2`, `dancer1` and `dancer2`, `companion1` and `companion2`, `effects`, `hud`). It measures a frame's pieces without reading a picture.
- `BUST_POLY_DUMP=FILE` writes the frame's scene polygons (texture, palette row, blend, corners with uv and colour), with `G <group>` lines between groups. `tools/dev/polydump.py DUMP...` prints each group's count, box, centroid and most used textures; several dumps (an automation's `shot()` sequence with `BUST_POLY_DUMP=auto`) give a track over time.
- Against a real RAM dump of the same view, `tools/stage/match_stage_packets.py RAM POLYS <reference>` matches the engine's polygons to the real stage packets by screen position.

## Automation scripts

`--auto FILE` (or `BUST_AUTO=FILE`) runs a Lua script that drives the engine through the paths a player uses; it reads only the script's input, never a connected controller's. A failed `expect` makes the run exit 1; so does a Lua error, which ends the script and is logged with its file and line.

| Function | What it does |
|---|---|
| `wait(n)`, `wait_until(f, n)` | wait n loops, or until `f()` is true |
| `press(b, ...)`, `hold(b, ...)`, `release(b, ...)` | pad buttons: `up down left right cross circle square triangle start select l1 r1 l2 r2` |
| `key(c)`, `type(s)` | a raw key (`` ` `` presses the console's key), or typed text; this `type` replaces Lua's own, so a script cannot ask a value's type with it |
| `touch(x, y)`, `lift()` | a finger down and up, with `--touch-sim` |
| `state()` | a read-only snapshot: `loop`, `screen`, `battle`, `camera`, the menu list and cursor, `select` (the 1P select: `slot`, `opponent`, `top`), `versus` (the versus select, player 1: `phase`, `stage`, `tag`, `hold`), `touch`, `draw` |
| `expect(cond, message)`, `log(...)` | check a value; write a line (`auto:` in the log) |
| `console(line)` | a debug console line, as typed (`console("speed max")`) |
| `shot(path)`, `env(name)`, `quit()` | a picture, an environment variable, the end |

Screens in `state().screen`: `title menu select versus options loading battle pause dance_view practice_result credits movie quit free_prompt`, and `frozen` and `console` in the debug freeze.

The scripts under `engine/scripts/auto/` are the working examples: `console.lua`, `keys_menu.lua`, `keys_battle.lua`, `menu_options.lua`, `practice.lua`, `round_reset.lua`, `layout_tour.lua`, `tour.lua`, `touch_sim.lua`, `touch_menu.lua`, `touch_layout.lua`, `fold.lua` and others.

```sh
SDL_AUDIODRIVER=dummy timeout 300 ./build/bust_a_groove --disc <disc tree> --battle --headless \
	--auto engine/scripts/auto/round_reset.lua
```

Write a unit test first and a headless shot second; reach for an automation script only for a path that runs through the main loop (a screen flow, input timing, a touch layout).

`bust_a_groove --ui-dump --disc DIR PAGE[:TAB] [--size WxH] [--phone] [--cursor N] [--lang L] [--png FILE] [--bench N]` prints a settings page as JSON: every text, plate, icon and pointer target with its box, role, font and the box of the pixels it drew, in a tree (page, list, rows, the bar and the tabs, then plates and what sits on them) with each node's parent, children in reading order, a key (its path from the root, which names it across dumps) and its size rules: whether its width and height are fixed, follow its content, follow the widest of a set, or fill the room it has. `tools/dev/ui_diff.py A.json B.json` lists what changed between two dumps. `--bench N` also draws the page N times and prints what one draw costs. `test_ui_layout` checks the pages from the same record: one font for each role on a page, words in the middle of their buttons and inside their plates, a target on every button, the bottom bar's margins ([MENUS.md "The UI record"](../../.claude/docs/engine/MENUS.md)).

`tests/ui_modes.sh DISC [WxH ...]` runs `scripts/auto/ui_modes.lua` and `ui_battle.lua` for each window size: the title, the main menu, the selects, the options pages and a battle at that window's shape, checking by number that the lists, the bottom bar and the touch buttons sit inside the frame, apart and on their sides. `JOBS=4` runs modes in parallel and `KEEP=1` keeps the logs. `test_ui_modes.c` and `test_view_sweep.c` make the same checks on the layout code alone at sixteen window shapes.

## Tracing and logging

| Variable or option | What it records |
|---|---|
| `BUST_TRACE=<file>` | one line per main-loop iteration, tab-separated `key=value`: the wall clock in microseconds, the game frames run, the screen, the music position, and in a battle the stage, phase, tick, beat, each dancer's command, clip, clip time and length, the camera and each dancer's drawn head point. The record to take for a bug that shows over time |
| `BUST_INPUT_LOG=<file>` | the human player's presses and the judgement: a `press` line at the tick that sampled a press (tick, beat, onset, the buttons, whether a latch kept them, the wait from read to tick) and a `judge` line at each change of the player's state |
| `BUST_TIMING_LOG=1` | once a second: draws and game frames, busy time and present time (upload, copy, flip), stalls with the battle's tick and the song's position, the round's reads and build |
| `BUST_TEXT_LOG=1` | each text cut to fit its room, and each text drawn past the frame's left or right edge |
| `BUST_SCRIPT_PROF=1` | the scripts' cost table at the end of the run |
| `BUST_TOUCH_LOG=1` | each frame a finger is down: the screen, the context, the buttons' space, the bits pressed |
| `--cue-debug` | every sound cue to stderr |
| `BUST_SLOW_IO=<MB/s>[,<ms a request>]` | every file read takes a slower drive's time, with a page cache |

Every message states its level where it is printed: `bust_errorf` (something failed or is missing), `bust_warnf` (the engine goes on with a stand-in), `bust_infof` (what happened), `bust_debugf` (what the engine is doing, such as the screen shown at each change; compiled out of a release build). Each prints on stderr and is kept in a ring of the last 128 lines, and in a development build every line also goes to `<state dir>/last_run.log` (at most 1 MB a run), flushed a line at a time, so a run that hangs or has no terminal leaves its last lines. A release build writes no log file. The console lists the kept lines, and the heaviest warning or error of the last 10 seconds is drawn in red along the bottom of the picture (F8 toggles it; `--error-line on|off` sets it for a run).

`BUST_BATTLE=1` boots straight into a battle as `--battle` does, for builds without a command line.

## Debug tools and the console

The developer's tools are one switch. On, they give the debug keys and the console; off, none of those keys does anything. The default is on in a normal build and off in a release build (`make RELEASE=1`). EXTRA > DEBUG keeps a choice; `--debug on|off` sets it for a run.

| Key | Action |
|---|---|
| F5, F6 | autoplay, and its level (LOW, GOOD, BEST) |
| F7 | the free camera (first person: W and S move, A and D strafe, Space and C go up and down, Shift is faster, the mouse or the arrows look; its keys override the game's bindings while it is on) |
| F8 | the error line |
| F9 | freeze the game loop (N steps one frame, H hides the debug layer) |
| R | reset the stage, with a half-second cooldown |
| the key under Esc | the debug console |

`--autoplay [low|good|best]` or `BUST_AUTOPLAY` starts autoplay before the first battle, so a headless run reaches the score tiers without input. `BUST_FORCE_TIER=N` pins the stages' tier instead.

**The console** opens on any screen as a box of its own over the picture: a title bar, a log with a scroll bar and an input line, in a fixed-pitch font. It is not part of the game's screens or their layout. The mouse drags it by its title, sizes it by its bottom right corner, closes it with the title's x, scrolls the log with the wheel or the scroll bar, selects text in the log and places the cursor on the input line. The input line is a line editor: Left, Right, Home and End move the cursor (by words with Ctrl, selecting with Shift), Ctrl-Backspace and Ctrl-Delete remove a word, Ctrl-C, Ctrl-X and Ctrl-V copy, cut and paste through the system's clipboard, Ctrl-U cuts the line and Ctrl-Y puts it back. Enter runs a line; an empty line runs nothing. Up and Down search the history (kept between runs) for the lines that begin with what is typed, and Down returns to the typed line. Page Up and Page Down scroll the log. Tab completes commands, arguments, `cheat` names and `system` rows and values, and a second Tab lists the choices in order. `help` lists the commands, `help menu` those for any screen and `help battle` the battle's. Opened by a person it stands over the running game (`live`, the default); `live off`, and an automated or capture run, freeze the game while it is open, as the debug freeze does. The commands include `state`, `dancers`, `hud`, `light`, `shadows`, `fog`, `auto`, `freecam`, `tier`, `cheat`, `system`, `ab` (the row last set by `system` back to its previous value and forth again, TEXTURE UPSCALING between OFF and AUTO before any), `pause`, `resume`, `step`, `speed`, `restart`, `reset`, `hold`, `stage`, `sky`, `fx`, `upscale` (ADAPTIVE's choices for the run: `upscale dancers off|2|3|4`, where `0` is `off` too, and `upscale detail whole|soft`), `battle`, `prof`, `lua CHUNK` and `mod check|pack|install|list`.

**The debug buttons** give the tools on a touch screen: EXTRA > DEBUG > DEBUG BUTTONS (off by default, absent from a release build) puts CONSOLE, FREEZE, A/B and METHOD at the top left of the screen while the debug tools are on, on OpenGL and Vulkan. CONSOLE opens and closes the console with the system's keyboard, FREEZE is F9, A/B runs `ab`, so two settings can be compared on the same picture, and METHOD steps texture upscaling to its next method for the run (the console's `upscale method next`); each shows the new value for two seconds in a box under the buttons. A desktop has CONSOLE and FREEZE on keys, so it shows A/B and METHOD alone, pressed with the mouse, whose pointer stays visible while they are up. The evidence is in [TESTING.md](../../.claude/docs/engine/TESTING.md) "Debug buttons".

**The control socket** gives the same commands to another process. `--console` opens it (`BUST_CONSOLE=1` for the same; `BUST_CONSOLE=<port>` listens on TCP `127.0.0.1:<port>`, loopback only), and `tools/dev/bustctl.py` talks to it: `loop` (the loop's counters), `dump` (a report with a backtrace), `lua <chunk>` (run on the main loop in the content scripts' Lua state), and every console command. No command opens an interactive prompt; `--pid` picks a process and `--port` the TCP form.

**The debuggable build** (`make DEBUGD=1`, or `tools/dev/build-frozen.sh`, which builds a snapshot of the working tree into `dist/` so later edits do not reach it) adds frame pointers and exported symbols, a watchdog that writes a report to `$XDG_RUNTIME_DIR/bust_a_groove-<pid>.report` when the main loop does not come round for 5 seconds (`kill -USR1 <pid>` writes it on demand), and `gdb -p <pid>` attaches.

`./build/bust_a_groove --selftest` checks the debug controls with no disc.

## Checks CI runs

Five jobs run on every push to `main` and on every pull request (`.github/workflows/ci.yml`). The release workflow (`release.yml`) runs the redaction check and the Linux build and tests again, and is the only one that builds Android, the Flatpak and the macOS and iOS packages; started by hand it builds them all and publishes nothing.

| Check | Command | What it enforces |
|---|---|---|
| Redaction | `.github/scripts/check_redaction.sh` | The tracked tree holds no game data and no personal path: no disc images, RAM dumps, executables, decoded payloads or anything under `proprietary/`, no `/home/<user>/` style paths, no large files. The repository holds structure, addresses and code only |
| Documentation links | `python3 tools/dev/check_doc_links.py` | Every referenced document resolves, and every quoted heading (`"SAVES"` after a document name) exists in it |
| Scripts' API documentation | `python3 tools/dev/check_api_doc.py` | The engine's scripts API (declared once in `engine/src/script/api_list.h`) and its documentation name the same functions |
| Python compile | `python -m compileall -q tools engine/tools engine/tests` | Every Python tool compiles |
| Linux build and tests | `make -j`, `make test-nodata`, then the CMake build, with the dummy SDL drivers | The engine builds, and every test that needs no game data passes |
| Windows | a build only | The engine builds and links; failures are reported without blocking |
| macOS and iOS | `.github/scripts/macos_cross.sh`, `engine/ports/ios/build.sh`, on a Linux machine | The sources compile and link for both; a break is a warning on the run, which stays green |

One check runs by hand and belongs before a commit that touches the reconstruction:

```sh
decomp/check.sh
```

It syntax-checks every reconstructed source in `decomp/` as both the PAL and the NTSC-U edition (`-DBUST_NTSC_U`).

Run the first three of the table before pushing a change to documents or scripts, and the whole of `make test` before a change to the engine's behaviour.
