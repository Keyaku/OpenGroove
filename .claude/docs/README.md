# Documentation

How Bust a Groove works, and how the OpenGroove engine rebuilds it. The game documents are written so that someone (or some program) could reimplement the game from them; the engine documents describe this repository's engine.

The game documents describe the PAL release (`SCES_013.13`) unless they say otherwise. Addresses are the executable's (loaded at `0x80010000`; file offset = address − `0x80010000` + `0x800`) or an overlay's load address. Facts are stated plainly with the evidence that lets them be checked; something inferred rather than read or measured says "Inferred". `tools/dev/check_doc_links.py` keeps the cross-references valid, and `tools/dev/verify_render_claims.py` and `verify_overlay_claims.py` re-read many of the stated numbers from the disc.

## The game

### Mechanics (`mechanics/`)

The rules as the player meets them. Reimplementations need these most.

- [`Timing.md`](mechanics/Timing.md): the beat clock, the per-stage beat tables, the chart streams, the tick rate, press timing.
- [`Prompts.md`](mechanics/Prompts.md): the pad input each move asks for, the opponent ladder table, moves to clips.
- [`Scoring.md`](mechanics/Scoring.md): move base values, combos and solos.
- [`Enthusiasm.md`](mechanics/Enthusiasm.md): the enthusiasm gauge, attacks and their damage, the round's end.
- [`AI.md`](mechanics/AI.md): how the computer opponent picks moves and attacks.
- [`Runs.md`](mechanics/Runs.md): a single-player run: dancer ids, the stage order, difficulty, costume B, the clear and unlock record, the continue countdown.
- [`Camera.md`](mechanics/Camera.md): the battle camera director.
- [`Placement.md`](mechanics/Placement.md): where the dancers stand and how they move on the stage.
- [`Effects.md`](mechanics/Effects.md): the dancers' spark bursts.
- [`Cues.md`](mechanics/Cues.md): which game event plays which sound, the music fade, the crowd.
- [`FrontEnd.md`](mechanics/FrontEnd.md): the screens and their flow, the menus, the selects, the HUD art.
- [`Options.md`](mechanics/Options.md): the option screen and the memory card saves.
- [`Random.md`](mechanics/Random.md): the random number stream.

### Rendering

- [`Rendering.md`](Rendering.md): the GTE projection, the transform chain, depth ordering, the camera, the floors and skies, lighting and the planar shadow.

### Formats (`formats/`)

- [`DiscImage.md`](formats/DiscImage.md): reading `.cue`/`.bin`/`.iso` dumps: sector layouts, ISO 9660, the raw-sector XA and STR files.
- [`Containers.md`](formats/Containers.md): the `DFS_`, `DBI_` and `BPE_` containers, the asset path table, the multilingual string table.
- [`Meshes.md`](formats/Meshes.md): dancer and stage meshes: the node stream, the per-node structures, primitive records, the vertex pool, the pose pass.
- [`Animations.md`](formats/Animations.md): the animation clips: the clip set, the e1 clip codec, clip names, playback speed, the alternate hands.
- [`Audio.md`](formats/Audio.md): the sound banks (VAB) and the CD-XA music, with the 40-song table.
- [`Str.md`](formats/Str.md): the STR movies: sectors, frames, the MDEC bitstream, the audio track.
- [`SaveIcon.md`](formats/SaveIcon.md): the memory card save header and its icon.

### The original's code (`decomp/`)

Notes for the C reconstruction in the repository's [`decomp/`](../decomp/README.md) directory.

- [`Functions.md`](decomp/Functions.md): the index of functions and static data.
- [`overlays.md`](decomp/overlays.md): which disc file holds the code of each mode, the overlay loader, the mode table.
- Per address range of the executable: [`a_800156c4.md`](decomp/a_800156c4.md) (clips, poses, camera), [`b_8001be08.md`](decomp/b_8001be08.md) (modes, charts, dancers, beats, text), [`c_80022958.md`](decomp/c_80022958.md) (scoring, HUD, state machines, scene graph), [`d_80029fb0.md`](decomp/d_80029fb0.md) (pads, lights, memory card, draw walkers, shadow), [`e_8002f628.md`](decomp/e_8002f628.md) (primitive packers, dancer controller, sound), [`f_8003586c.md`](decomp/f_8003586c.md) (sprites, stage draw, loader, CD-XA).
- Per overlay: [`overlay_adver.md`](decomp/overlay_adver.md) (logos, movies, title, main menu, options), [`overlay_select.md`](decomp/overlay_select.md) (the selects), [`overlay_ending.md`](decomp/overlay_ending.md) (credits), [`overlay_view.md`](decomp/overlay_view.md) (Dance View), [`overlay_stages.md`](decomp/overlay_stages.md) (the twelve stages), [`overlay_dancers.md`](decomp/overlay_dancers.md) (the fourteen dancers).
- Other editions: [`ntsc.md`](decomp/ntsc.md) (NTSC-U against PAL), [`japan.md`](decomp/japan.md) (the Japanese first edition).

### Method

- [`PcsxRedux.md`](PcsxRedux.md): the pcsx-redux emulator as the live oracle: driving the game from Lua, dumping state, running overlay code on a RAM dump.

## The engine (`engine/`)

The engine's README ([`../engine/README.md`](../engine/README.md)) covers building, running and the source layout.

- [`ARCHITECTURE.md`](engine/ARCHITECTURE.md): the layers, the main loop, loading, the renderers, the save slots.
- [`BATTLE.md`](engine/BATTLE.md): the battle's rules and modules.
- [`RULES.md`](engine/RULES.md): the rule tables taken from the disc, and the engine's own defaults.
- [`STAGES.md`](engine/STAGES.md): what a stage is, stages of their own, the debug stage.
- [`CHARTS.md`](engine/CHARTS.md): a round's chart: tempo, turns and solos, named sections, what a stage script sees of it.
- [`MODDING.md`](engine/MODDING.md): making a mod, step by step through the example stage: the package, credit, the set, the round, the show, a dancer.
- [`CONTENT.md`](engine/CONTENT.md): the data files, the Lua runtime and API, automation, the roster, custom dancers and stages, mods.
- [`PORTABILITY.md`](engine/PORTABILITY.md): what the engine needs from the disc, and running without it.
- [`MENUS.md`](engine/MENUS.md): the menus and screens as built.
- [`TUTORIAL.md`](engine/TUTORIAL.md): the Tutorial: its select and roulette, the round's two parts, the director and its lessons.
- [`SETTINGS.md`](engine/SETTINGS.md): the PC settings.
- [`LAYOUT.md`](engine/LAYOUT.md): the screens' coordinates as data, anchors, frames narrower than 4:3.
- [`CONTROLLERS.md`](engine/CONTROLLERS.md): controllers, Steam Input, the button icons, touch screens.
- [`REGIONS.md`](engine/REGIONS.md): running the PAL, NTSC-U and Japanese discs.
- [`LANGUAGES.md`](engine/LANGUAGES.md): the five languages, the disc's words and the label table.
- [`FONTS.md`](engine/FONTS.md): the disc's lettering and the open fonts used where it is missing.
- [`TESTING.md`](engine/TESTING.md): the test suite, oracles, automation, tracing and the debug console.
- [`RESOURCES.md`](engine/RESOURCES.md): CPU, GPU, memory and I/O use.
- [`DISTRIBUTION.md`](engine/DISTRIBUTION.md): platforms, release builds, the asset pack and `bustpack`, the application icons.
- [`SHADERS.md`](engine/SHADERS.md): shader effects and the light models.
- [`VULKAN.md`](engine/VULKAN.md): the Vulkan back end (built in; `make VULKAN=0` leaves it out).
- [`NETPLAY.md`](engine/NETPLAY.md): two devices in one versus round: what they agree on, the session, the messages, the transports (UDP, streams, Bluetooth, the rendezvous), the app.
- [`RETROACHIEVEMENTS.md`](engine/RETROACHIEVEMENTS.md): the original game's RetroAchievements in casual mode: the rules a port follows, the disc's hash, the console's memory served to rcheevos, the memory map (each address the set reads, from the engine's state, checked against the real game's), the client.
- [`ANDROID.md`](engine/ANDROID.md), [`IOS.md`](engine/IOS.md): the Android and iOS ports.
- [`PSP.md`](engine/PSP.md): the PSP build (starts and plays a round in an emulator, drawn by the PSP's graphics chip through the fixed-function pipeline's driver, below playing speed), the driver, and what was measured there.

## Tools

The tools used for the research and their usage: [`../tools/README.md`](../tools/README.md).
