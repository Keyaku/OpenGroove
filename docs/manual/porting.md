# Porting: the platform layer

The engine's shared code (`engine/src/`) is the same on every machine. What differs from one machine to the next is kept behind a platform layer, so that a port is a folder of its own instead of conditions spread through the engine. This page describes that layer and how to add a machine to it. The desktop, Android and iOS builds go through it too; it helps most on hardware that is neither a desktop nor a phone: a handheld or a console, with a fixed screen, one small processor and a graphics chip without shaders.

[PSP](psp.md) is the worked example of such a port. The platforms as a user meets them are in [platforms.md](platforms.md).

## The parts

| Part | Where | What it covers |
|---|---|---|
| System layer | `engine/src/platform/` | Window, input, audio output, clock and files, over SDL3. A machine with an SDL3 port starts with most of this done. |
| Machine questions | `engine/src/util/machine.h` | What the machine is like: a phone or not, one window, how many processors, usable sockets. |
| Start-up | the port's own `main`, optional | The folders, the memory, the clocks, a command line, before the engine starts. |
| Fixed-function pipeline | `engine/src/gfx/ff.h` | Drawing on a graphics chip that has no shaders, through a small driver. |
| Double-precision arithmetic | `engine/src/platform/softdouble.c`, optional | For a processor whose floating-point unit is single precision only. |

The game's rules, content scripts, menus, scoring, music timing and saves sit above all of these and do not know which machine they run on.

```mermaid
flowchart TD
	G["Game, content scripts, menus"] --> R["Renderer: scene, projection, lighting, sort"]
	G --> S["System layer (SDL3)"]
	R --> SH["OpenGL / Vulkan back ends"]
	R --> FF["Fixed-function pipeline"]
	FF --> D["The machine's driver"]
	M["machine.h: the port's answers"] -.-> G
	M -.-> S
```

## A port's folder

Each machine that is not a desktop computer has a folder in `engine/ports/`:

| Port | Its own code |
|---|---|
| `android/` | The answers. Android's interface is in the shared code, beside the desktop systems'. |
| `ios/` | The answers. Apple's interface is in the shared code as well. |
| `psp/` | The answers, a start-up and a graphics driver. The shared code never names the PSP. |

A folder holds the build and packaging scripts, and a `src/` for the port's C. Only that port's build compiles it. A port does not carry its own copy of any engine file.

## Answering the questions

`machine.h` asks each question as a macro with a desktop's answer as the default. A port answers only where its machine differs, in a header its build names with `BUST_MACHINE_H`.

| Question | Default | Meaning |
|---|---|---|
| `BUST_MACHINE_PHONE` | 0 | A phone or tablet: touch first, a phone's layouts. 1 Android, 2 iOS. |
| `BUST_MACHINE_PROCESSORS` | 0 | A fixed number of processors; 0 asks the system. |
| `BUST_MACHINE_ONE_WINDOW` | 0 | One window that fills the screen. |
| `BUST_MACHINE_SCREEN_KEYBOARD` | 0 | Text is typed on an on-screen keyboard. |
| `BUST_MACHINE_DEVICE_PATHS` | 0 | Absolute paths start with a device name (`ms0:/`). |
| `BUST_MACHINE_PACKS_ONLY` | 0 | No disc is read; the game comes from a pack. |
| `BUST_MACHINE_DIALOGS` | 1 | The system has file dialogs and can start another program. |
| `BUST_PUMP_EVERY` | 1 | How many input reads share one run of the system's event pump, where that pump is slow. |
| `BUST_NET_NONE` | 0 | No sockets that netplay can use. |
| `BUST_NO_UPNP` | undefined | Defined: the UPnP library is left out. |
| `BUST_MACHINE_CLOCK` | 0 | The program can ask for a processor clock. The port says which clock each frame rate needs. |
| `BUST_MACHINE_MAIN` | 0 | The port has its own `main`, which then calls `bust_engine_main`. |
| `BUST_MACHINE_CHIP` | 0 | The port has a driver for the fixed-function pipeline. |
| `BUST_MACHINE_NO_VIDEO` | 0 | SDL is built without its video part: no window, the chip's driver is the only renderer, and the software renderer is left out. The port gives the screen's size (`BUST_MACHINE_SCREEN_W`, `BUST_MACHINE_SCREEN_H`). |

Two rules keep this workable:

- The shared code never tests for a machine by its compiler macro. If a port needs a difference the list does not have, add a question with a desktop's answer as its default. A second machine with the same trait then needs no new code.
- Calls into an operating system (Windows, Linux, Apple's systems, Android) are a separate matter. They are guarded by that system's macro at the place of the call.

## Drawing without shaders

The OpenGL and Vulkan back ends expect a programmable GPU. The fixed-function pipeline is for the others. The engine does the work every such machine needs (projection, lighting, clipping, the draw order, grouping faces that share a texture and a blend) and hands the result to a driver. The driver only translates it into the chip's commands.

A driver is a table of functions, `bust_ff_driver`, and a description of the chip's limits (largest texture, screen size, refresh rate). Any function may be left out, so a driver can start small and take over more work as it grows:

1. **Draw and show.** Take textures and palettes as they change, begin a frame, draw runs of triangles and quads, put the frame on the screen. This is a complete renderer. The processor still transforms every mesh.
2. **Keep corners.** Each mesh corner is written once a frame, in memory the chip reads, and faces refer to it by position. This removes most of the copying.
3. **Transform on the chip.** The driver takes the meshes once and then only their matrices each frame. The chip projects them and orders them with a depth buffer. This is the largest saving on a slow processor. The engine still sorts the faces a depth buffer cannot order, such as transparent ones.
4. **Light on a vector unit.** The driver may supply its own light calculation.
5. **Pace by the screen.** With a fixed refresh rate the driver counts the screen's blanks and the engine times its frames by them. With a spare frame buffer, finished frames can also be queued, so that one slow frame does not delay the next.

At levels 1 and 2 the picture has the console's texture mapping and draw order. From level 3 on, textures follow the perspective and mesh corners are not rounded to whole pixels, so the picture is close to the console's but not identical.

The parts that are not specific to one chip are shared: buffer queuing and blank timing (`gfx/ff_screen.h`), corner placement (`gfx/ff_place.h`) and texture formats with the transparency kinds in the alpha channel (`gfx/ff.h`).

## What weak hardware gets from the shared code

These apply to every build:

- Songs, sounds and movies are decoded as they play, so none of them is held in memory whole.
- Saves are written by a background thread.
- The content scripts allocate nothing while a round plays, which avoids garbage-collection pauses.
- A machine can be limited to one graphics set. Its settings screen then lists only the rows that apply.
- Packs can be made with a lighter song and movie compression (`bustpack pack --quick`), for processors that cannot run the default one in real time.

## Adding a machine

1. **Create `engine/ports/<machine>/`** with a build script and a `src/`. Compile `engine/src/` and the vendored Lua, and leave out what the machine cannot use: Vulkan, RetroAchievements, the debug socket. `ports/psp/CMakeLists.txt` is a short example. A C11 compiler and SDL3 are assumed; where there is no SDL3 port, `engine/src/platform/sdl.c` is the file to replace.
2. **Write the answers** in `src/<machine>_machine.h` and name the header in the build.
3. **Get it to start.** Add a `main` if the machine needs its folders or memory set up. The software renderer needs no driver, so the menus can be checked before any graphics work.
4. **Write the driver**, one level at a time.
5. **Measure, then optimise.** `BUST_SECT=N` logs the time of each part of a frame. Use the machine's own hardware for each job where it has some.
6. **Document the port** in this folder, and in `.claude/docs/engine/` with the measurements.

The pipeline can be tested on a desktop, without the machine:

- `BUST_FF=1` with the software renderer runs the game through a reference driver, whose picture matches the software renderer's pixel for pixel.
- `test_ff`, `test_ff_screen`, `test_mesh_chip` and `test_chip_scene` cover the pipeline, and `test_softdouble` the arithmetic.

## What the layer does not solve

- **Memory.** The engine's code and fixed tables take about 13 MB on the PSP before any content is loaded, and a battle's heap reaches about 12 MB more. The first PSP model, with 24 MB for a program, is still too small for that. A machine of that size needs the engine's memory use cut down, not only a port. On a machine without paged memory, build the code that no round runs for size, keep large buffers out of records that are held for the whole run, and hold the disc's data as the disc packs it, decoding the part in use: the engine decodes a clip's curves when the clip plays and frees a mesh's decoded faces once the renderer has the mesh.
- **Lua.** The stages, dancers and effects are Lua scripts, whose numbers are double precision. A processor without hardware floating point runs them slowly.
- **Big-endian processors.** File formats are read through byte-order-safe accessors, but every machine the engine runs on so far is little-endian.

The full contract of each part is in [ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md "A machine's port"), and in the headers named above.
