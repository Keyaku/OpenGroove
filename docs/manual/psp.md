# PSP

OpenGroove builds as a PSP program (`EBOOT.PBP`) and plays the whole single-device game: the movies, the menus and rounds on all twelve stages, at 60 pictures a second.

**Status: work in progress, tested in an emulator only.** Everything on this page was measured in PPSSPP. It has not been run on a real PSP. There is no ready-made download; you build it from source.

The port is built on the engine's platform layer, described in [porting.md](porting.md).

## What you need

- **A PSP-2000 (Slim), PSP-3000, PSP Go or PSP Street.** The program asks for the extra memory these models have. The first model (PSP-1000) gives a program 24 MB: the game fits it in the emulator, a round and a title left running through its demo and movie alike, with about 3 MB to spare, but the program has not been tried on one.
- **Custom firmware** on a real device, since the program is not signed by Sony.
- **About 300 MB free** on the memory stick: about 256 MB for the game's pack, 22 MB for the program, and the saves.
- **Your own disc**, dumped as `.cue` / `.bin`.
- **A Linux or macOS computer to build on**, with `cmake`, `curl`, `tar`, and what the [desktop build](building.md) needs for making the pack.

## Building the EBOOT

From `engine/`:

```sh
ports/psp/build.sh
```

The first run downloads the open-source [pspdev](https://github.com/pspdev/pspdev) toolchain into `build/psp-deps/`. To use one you already have, set `PSPDEV` to its folder. `RELEASE=1` leaves the debug tools out and writes the log to `log.txt` beside the program.

The result is a complete folder, `build/psp/game/`:

| In the folder | What |
|---|---|
| `EBOOT.PBP` | The program |
| `scripts/`, `fonts/` | The engine's scripts and fonts |
| `packs/` | Where the game's pack goes; empty after the first build |

Then make the pack from your disc:

```sh
make                                      # builds bustpack with the desktop game
build/bustpack pack --quick --disc "<dump>.cue" --out build/psp/game/packs/game.bustpak
```

`--quick` matters. The default pack is smaller, but its songs and movies use a compression the PSP's processor cannot decode in real time.

## Running it

### In PPSSPP

Open `build/psp/game/EBOOT.PBP` in PPSSPP. PPSSPP must be able to read the folder; its Flatpak needs access given to it (`--filesystem=<folder>`).

`tools/platform/run.sh psp` builds and launches in one step. `ports/psp/run.sh 60` runs 60 seconds in PPSSPP's headless runner and prints the engine's log.

### On a real PSP (untested)

These steps follow how PSP homebrew is normally installed. Nobody has confirmed them with this program.

1. Install custom firmware on the PSP.
2. Connect the PSP by USB, or put the memory stick in a card reader.
3. Copy the whole `build/psp/game/` folder to `PSP/GAME/OpenGroove/` on the memory stick, so that `EBOOT.PBP` is at `PSP/GAME/OpenGroove/EBOOT.PBP` and the pack is in `packs/` beside it.
4. On the PSP, start OpenGroove from Game > Memory Stick.

Settings and saves are written into the same folder (`config/`, `data/`). Keep them when you update the program.

If it does not start or misbehaves, a [compatibility report](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml) is very welcome. Include the model, the firmware and the log: `log.txt` in a release build, `state/bust_a_groove/last_run.log` otherwise.

## What differs from the other versions

- **One graphics set:** the PS1 look in 15-bit colour, drawn for the 480 x 272 screen. RENDER ASPECT (filled or 4:3), DITHERING and FRAME RATE are the only picture settings. The menus are wider than the screen (the original's are 512 columns in a 4:3 picture, 678 with the sides filled): they are drawn at their own size and blended down to it, so their lettering keeps every stroke.
- **Two players:** two PSPs play each other over their own Wi-Fi, with no router: EXTRA > NETWORK, one picks HOST A GAME, the other JOIN A GAME (the WLAN switch on). It has been tried in an emulator only. The other ways of [network play](netplay.md) are not there: a PSP does not meet a phone or a computer.
- **Not included:** RetroAchievements, shader effects, importing a disc on the device, and the mod tools (checking, packing and installing a mod).
- **Changing packs** in GAME DATA closes the program; the new pack is used at the next start.
- **The picture is close to the console's, not identical.** The PSP's chip maps textures with perspective, and mesh corners are not rounded to whole pixels.

## Clock frequencies

A PSP's processor can run at up to 333 MHz and starts programs at 222 MHz. A lower clock uses less battery, so the engine asks for the lowest one that holds what is on screen:

| On screen | Processor | Bus |
|---|---|---|
| FRAME RATE 60 (the default) | 222 MHz | 111 MHz |
| FRAME RATE 30 | 133 MHz | 66 MHz |
| A movie, at either rate | 190 MHz | 95 MHz |

It never asks for more than 222 MHz. The clock changes with the setting and around each movie; it is not a setting of its own.

If the system holds a lower clock than the 60 setting needs, as some custom firmware can be set to do, rounds are drawn at 30 and the menus stay at the chosen rate. The game's speed and the music are the same at every rate.

In PPSSPP, over one round on each of the twelve stages:

| Setting | Clock | Late pictures |
|---|---|---|
| 60 | 222 MHz | 0 of 112,800 |
| 30 | 133 MHz | 17 of 54,600 |

PPSSPP does not count the time lost to cache misses or the graphics chip's own drawing time. A real PSP will be slower than these figures suggest, and may need higher clocks. They are set by three constants at the top of the clock code in `engine/ports/psp/src/main.c`.

## How it uses the hardware

| Job | Done by |
|---|---|
| Drawing, texturing, blending, dithering | Graphics chip |
| Moving and projecting the dancers, stage, floor and shadows | Graphics chip, with its bone matrices |
| Depth order of those meshes | Graphics chip's depth buffer |
| Lighting | Vector unit (VFPU) |
| Animation poses | Processor, in single-precision hardware |
| Sky, HUD, menus, transparent faces | Processor transforms and sorts, graphics chip draws |
| Game rules and Lua scripts | Processor |
| Sound mixing, song and movie decoding | Processor |
| Second processor (Media Engine) | Not used |

**Graphics.** Textures stay in the original's palette form (8 bits a texel). The console's blends, its transparency mask and its dithering are all native states of the chip. Three frame buffers in the chip's own 2 MB let a finished frame wait for the screen while the next one is drawn, so one slow frame does not delay the next.

**Lighting.** The original's light model uses negative colours and strengths above one, which the chip's own lights cannot express. It runs on the vector unit instead.

**Faces the chip cannot draw as the console did.** Faces too near the camera, or larger than the console would draw, go through the processor for that frame.

**Double precision.** The PSP has no hardware for it, and Lua's numbers need it. The engine has its own routines for this, exact to the bit and faster than the compiler's (`engine/src/platform/softdouble.c`).

**Loading.** Songs and movies are read and unpacked a piece at a time by a low-priority thread, and saves are written the same way, so none of them holds up a frame.

## How the port is built

The port is five source files in `engine/ports/psp/src/`. The shared engine code does not mention the PSP.

| File | What |
|---|---|
| `psp_machine.h` | The PSP's answers to the engine's questions about its machine |
| `main.c` | Start-up: the folders beside `EBOOT.PBP`, `env.txt`, the clocks, the heap |
| `gu.c` | The driver that turns the engine's frames into commands for the graphics chip |
| `adhoc.c` | Play between two consoles over their own radio |
| `random.c` | Random numbers for the encryption keys, from the console's own state |

SDL3 supplies the buttons, sound output and threads. The build script compiles it without its video part: the port's graphics driver owns the screen, so there is no SDL window, and the engine's software renderer is not in the program either. The graphics chip has no shaders, so the OpenGL and Vulkan renderers cannot run; the [fixed-function pipeline](porting.md#drawing-without-shaders) takes their place.

Three things brought a round to 60 at 222 MHz:

- **Moving the mesh work to the graphics chip and the vector unit.** With the processor doing it, a round needed 300 MHz.
- **Removing hidden costs:** double-precision arithmetic in the drawing code, tables created by scripts every frame, sounds decoded whole when they start.
- **Timing frames by the screen's own refresh** rather than by a clock.

A PSP has no paged memory, so what the heap once reached stays the program's need. Four things keep it inside the first model's 24 MB:

- **Large blocks apart from small ones.** The heap is one region. Blocks under 4 KB grow up from its start in the C library's heap; larger ones are placed from its end down by the port's own allocator (`util/bigheap.h`). A small block that stays for the whole run can then never sit between two large ones that come and go, which is what cut the free memory into pieces no large block fitted.
- **Nothing held twice.** A texture is kept either by the renderer, where the chip reads it in place, or as the driver's copy in the chip's row layout, never as both. A movie's picture is read in place.
- **One round at a time.** The last round's models, textures, files, script tables and script code go before the next round's are read, and before the menus or a movie take over.
- **Buffers sized to their use:** the display list, the stacks, a load's scratch memory, the option pages' tables, the stages' definitions and the layout's cache (blocks of what the disc holds and of the names read, not tables at their limits). The finale's song is opened only in a round heading for its finale.

For debugging, `env.txt` beside `EBOOT.PBP` holds `KEY=VALUE` lines for the engine's environment variables, and `BUST_ARGS` there is the command line. For example, `BUST_ARGS=--battle --stage 2 --autoplay` starts a round directly.

## Possible improvements

None of these is planned. They are starting points for anyone who picks the port up. The gains are estimates until measured on a device.

**First: run it on a real PSP.** The emulator hides cache misses and drawing time, so a real device decides which of the rest matter.

In the port:

- **Rearranged ("swizzled") textures.** The chip reads textures faster when their texels are stored in small blocks. The driver gives it plain rows. This costs nothing in PPSSPP and may matter on a device.
- **Textures in the chip's own memory.** All textures are read from main memory. The space beside the frame buffers is small, but the most used ones might fit.
- **Smaller vertices.** Mesh positions are 32-bit floats; 16-bit ones would halve the data the chip reads for them.
- **The Media Engine for sound.** Mixing and unpacking songs takes about 9 % of the processor at 222 MHz. Moving it to the second processor would free that time, but it has no access to the system's functions and its cache must be managed by hand.
- **The vector unit for more jobs:** poses, and the sky's and HUD's transforms.

In the engine:

- **Movies without the second compression** in a quick pack: about 5 MB larger, and less work a second while they play.
- **The PSP-1000.** The program's code and fixed tables take about 9 MB, the heap about 12 MB at the most (a round, or the title left through many turns of demo and opening movie) and the threads' stacks under 1 MB, within the first model's 24 MB. This is measured in the emulator; it has not run on a PSP-1000. What holds the memory is listed in `.claude/docs/engine/PSP.md` "Memory".

Measurements and the driver's details are in the research record, [PSP.md](../../.claude/docs/engine/PSP.md).
