# Overview

OpenGroove is an engine for Bust a Groove (PlayStation, 1998), written in C11 on SDL3. It plays the game from the player's own disc: the dancers, the stages, the music, the rules, the menus and the movies all come from the disc at run time. The repository holds the engine, the research it rests on and the tools used for that research; it holds no game data.

## What the engine does

The engine does three things with a disc.

1. **It reads the disc.** The input is a dump of the player's disc (a `.cue`/`.bin` pair, a raw `.bin`, a cooked `.iso`), an extracted disc tree, or an asset pack made from one of these. The readers for the disc image, ISO 9660, the game's containers and its texture, sound, music and movie formats are the engine's own (`engine/src/format/`; the formats are in [DiscImage.md](../../.claude/docs/formats/DiscImage.md) and [Containers.md](../../.claude/docs/formats/Containers.md)).
2. **It extracts the disc's content once.** The tables the game keeps in its executable and in its overlays (the stages' charts and floors, the dancers' rigs, the rule tables, the fonts, the option pages) are written once into a content root of plain-text `.bdat` files. Where a table exists only as code that builds it, the extractor runs the game's own overlay code in a MIPS interpreter and keeps what it writes. The extraction runs on the first start of each build of the engine and takes a few seconds; later starts read the content root.
3. **It runs the game.** The battle's rules, the camera director, the dancers' animation, the stages' behaviours and the front end are rebuilt from the reverse engineering and run at the original's clock, drawn by one of three renderers.

The editions it runs are the PAL release (`SCES_013.13`, in English, French, German, Italian and Spanish), the NTSC-U release (`SCUS_942.63`) and the Japanese first edition (`SLPS_012.32`). The edition is detected from the disc; the differences between them (addresses, clock, display, file names) are kept in one module ([REGIONS.md](../../.claude/docs/engine/REGIONS.md)).

Without a disc the engine still starts: the menus run on drawn template screens, the roster is empty and a mode reports that no characters are loaded. A content root alone gives the roster and the rules; playing a round needs the disc's meshes, clips, textures and music, or a pack made from them ([PORTABILITY.md](../../.claude/docs/engine/PORTABILITY.md)).

### The original by default, enhancements as settings

The original's behaviour is the default. The rules, the timings, the camera, the projection arithmetic, the draw order, the lighting and the picture's rate follow the original's code, and the engine's tests check them against values read from the real game (see [testing](testing.md)).

Everything the original could not do is a setting the player turns on: a higher render resolution, widescreen, a floating-point projection with perspective-correct textures, a depth buffer, a softer light model, motion drawn between the game's ticks at the display's rate, remapped controls, six save slots, mods and custom content, shader effects. The settings are runtime state and most of them apply between two frames ([SETTINGS.md](../../.claude/docs/engine/SETTINGS.md)).

### Platforms and renderers

The engine builds for Linux, Windows and macOS on the desktop, and for Android and iOS. SDL3 is the only library it links beyond the C library: it provides the window, the audio device, the controllers, the clock and the threads. Lua 5.4 is vendored, and the PNG, JPEG, FLAC, DEFLATE, zip, glTF and font readers are the engine's own ([building](building.md), [platforms](platforms.md)).

Three renderers draw the same primitives:

| Renderer | Role |
|---|---|
| Software rasteriser | the reference: the console's rasterisation rules in integer screen space, bit-reproducible across machines; the headless path and the fallback where no GPU API is available |
| OpenGL | OpenGL 3.3 core, else OpenGL ES 3.0, else OpenGL ES 2.0 (the last without shader effects) |
| Vulkan | Vulkan 1.3; built in by default, left out with `make VULKAN=0` |

The renderer can be changed while the game runs. [Rendering](rendering.md) describes them.

## The repository

| Directory | What it holds |
|---|---|
| `engine/` | the engine: the C sources (`src/`), its own content (`scripts/`: data tables, menus, layouts, translations, stage and effect scripts, automation scripts), an example mod (`examples/`), the programs built with it (`tools/`: `bustpack` and research helpers), the Android and iOS build trees, the test suite (`tests/`) and the vendored Lua (`third_party/`) |
| `docs/` | the documentation: this manual (`docs/manual/`) and the research record (`.claude/docs/`): how the original game works (its mechanics, formats, rendering and code) and the engine's design notes |
| `decomp/` | a readable C reconstruction of the original executable and its overlays, at the original's addresses ([decomp/README.md](../../decomp/README.md)); the reference the engine's behaviour is checked against |
| `tools/` | research and maintenance tools: Python extractors and checkers, pcsx-redux Lua scripts for tracing the real game, shell helpers ([tools/README.md](../../tools/README.md)) |

Anything taken from a disc (images, RAM dumps, unpacked containers, generated content roots) lives under the git-ignored `proprietary/` directory or the engine's data directory, never in the repository. The repository names dancers and stages only by the disc's four-letter codes (FRIE, KAPO, HEAT, ...); their names come from the disc or a mod at run time.

## Concepts

### The disc tree, the disc image and the pack

A **disc tree** is the disc's file system extracted to a directory: `BIN1/`, `DFS1/`, `PLAYER1E/`, `PLAYER2/`, `STAGEE/`, `XA/`, `STR/` and the executable. Its `XA/` (music) and `STR/` (movies) files must hold the raw 2352-byte sectors: the ISO view's 2048-byte sectors drop part of each music sector ([Audio.md](../../.claude/docs/formats/Audio.md)).

A **disc image** named on the command line is extracted once into a tree under the engine's data directory (`<data dir>/discs/<image name>/`) and remembered, so later runs need no argument.

An **asset pack** (`.bustpak`) is one file made from the player's disc by `bustpack` or by the first-start window: textures as PNG, sound banks as FLAC, meshes, clips, movies and songs as the disc's bytes, and the extracted content root inside it. The engine runs from a pack alone, and a frame drawn from a pack is the same pixels as one drawn from the tree ([DISTRIBUTION.md](../../.claude/docs/engine/DISTRIBUTION.md)). A first start with no disc known opens a window that takes an image or a pack and makes the edition's pack in `<data dir>/packs/`.

### The content root and its `.bdat` files

The **content root** is the directory the extractor writes: one file per stage (`stages/<code>.bdat`) and per dancer (`dancers/<code>.bdat`), the move table (`moves.bdat`), the rule tables (`rules.bdat`), the song table (`music.bdat`), the edition (`edition.bdat`), a version (`version.bdat`), and per language a `language-<l>/` directory with the fonts, the option pages and the Dance View's tables. A root whose version differs from the build's, or one extracted from another edition, is extracted again.

A **`.bdat` file** is line-based text: `[section]` headers with `key = values` lines, or `[table: col col ...]` headers with rows of values. It holds numbers, words and strings, no code. The engine knows every kind of file's sections and columns, so an unknown key or a short row is reported with its file and line. A stage or dancer is read in layers: the generated file, then the engine's own file of the same name under `engine/scripts/data/`, then a custom stage's or a mod's ([CONTENT.md](../../.claude/docs/engine/CONTENT.md)).

Content is read once at start into C structures, the **registries**, which the rest of the engine reads. See [content](content.md).

### The Lua content

Behaviour that belongs to one dancer, one stage or one screen lives in Lua, not in C: a stage's gimmicks (its moving props, its lights, its screens), an attack's effect, a menu row's action, an automation script. The C core keeps what every round shares: the formats, the GTE arithmetic, the renderer, the mixer, the rigging and posing, and the battle's rules. A script receives its parameters from the `.bdat` files; a parameter may name the address in the game's overlay that holds the value, and the engine reads it from the disc. Scripts run in one Lua state with no file or operating-system access, and an error in a script is reported without stopping the engine. See [scripting](scripting.md) and [modding](modding.md).

### The run, the round and the battle

A **round** is one song against one opponent on that opponent's stage. A **run** is the ladder of up to twelve rounds from the first opponent to the end, with its own random-number stream, difficulty and score total ([Runs.md](../../.claude/docs/mechanics/Runs.md)). The **battle** is the rules layer of a round: the beat clock and the stage's chart, the pad history and the matcher that turns presses into move codes, scoring, the enthusiasm gauge, attacks and the computer opponent ([BATTLE.md](../../.claude/docs/engine/BATTLE.md)). Free Play, versus, practice, the Tutorial, the Dance View and the title's demonstration battle run the same battle with other rules around it.

### The tick and the game frame

The game's clock is the **tick**: one vertical blank of the console the edition ran on, 49.75 Hz on PAL and 59.82 Hz on the NTSC editions ([Timing.md](../../.claude/docs/mechanics/Timing.md "The tick rate")). The charts, the clips' rates and every timer are written in ticks, so the engine advances the battle by whole ticks at that rate whatever the display does.

A **game frame** is two ticks: the original runs its turn handlers, its camera director, its stage code and its lights once per game frame, and the console shows a new battle picture once per game frame ([overlays.md](../../.claude/docs/decomp/overlays.md "The picture's rate")). The engine keeps that rhythm in the game's state and, under the graphics types that allow it, draws the motion between ticks at the display's own rate. See [architecture](architecture.md).

### The presets

A **graphics type** (preset) sets the renderer, the render resolution and aspect, the filter, the colour depth, the projection, the texturing, the depth handling, the lighting and the fog together:

| Preset | What it gives |
|---|---|
| PS1 (ORIGINAL) | the console's look and motion: 512 x 256, 4:3, hard pixels, 15-bit dithered colour, the integer projection, affine textures, the painter's sort, the original lighting and fog, a new battle picture once per game frame; its rows are locked |
| PS1 (CUSTOM) | PS1 (ORIGINAL)'s values and motion as a start, with its rows open to change |
| PERFORMANCE | PS1 (ORIGINAL)'s picture at the window's resolution, drawn every frame with the motion between ticks |
| ENHANCED | the window's own size and shape, filtered 24-bit colour, the floating-point projection with perspective-correct textures, a depth buffer among the dancers' faces, the soft light model, no depth fog, on the faster of OpenGL and Vulkan on the machine |
| CUSTOM | any other combination: changing one row of a preset by hand leaves it for CUSTOM |

`--preset original|ps1-custom|performance|enhanced|custom` chooses one from the command line ([running](running.md)).

### Save slots and settings

The original keeps one save on a memory card. The engine keeps six **save slots**, each with its own progress (the clear and unlock record, the difficulty, the scores) and its own input bindings, in the original's save block layout. The **settings** (resolution, renderer, volumes, language) are shared by all slots. Both are saved automatically after a change, at a round's end and on exit; only what changed is written, so a run that changed nothing writes nothing. Each slot is written twice, the slot and its autosave copy beside it (`slotN.bin.autosave`). At every start each slot is checked against its copy: a damaged or missing slot is restored from the copy, and when one of the two is simply further along (more songs played, higher scores, more clears and unlocks) the other is brought up to it. When each holds progress the other lacks, SAVES opens before the title and asks whether to take the autosave copy over the slot (YES) or keep the slot (NO); the files are left as they are until then.
