# Architecture

This page describes how the engine is put together: the source directories and their roles, the main loop and its clocks, the path of the data from the disc to the screen, the threads, and how the engine keeps its memory and its other resources within budget. The [overview](overview.md) introduces the terms used here.

## Design

The engine is a pipeline whose stages do not reach into each other's memory:

```
  disc / pack ──> decode ──> model ──> scene ──> render ──> picture
                    │          │         │         ▲
                    │          │         └──> rules┘
                    │          └──> animation
                    └──> sound
```

| Stage | Responsibility | Output |
|---|---|---|
| decode | turn a container's bytes into typed records | meshes, textures, clips, sound banks, camera paths, songs |
| model | interpret the records: hierarchy, materials, animation curves | a posed skeleton with per-node transforms |
| scene | place the models, run the rules, build the camera | the frame's primitives |
| render | cull, order, shade and rasterise | pixels |

The renderer takes primitives and knows nothing about meshes; the scene knows nothing about pixels. The projection is an interface between the two, and each unit conversion happens once, where data enters the world. A new target therefore changes one directory at a time: the projection in `app/projection.c`, the camera in `app/camera.c`, the rasteriser in `gfx/`, the platform in `platform/`, a source format in `format/` ([ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md "Porting")).

Content and flow live outside the C core: data in `.bdat` files, behaviour in Lua, art in files of formats the engine reads ([content](content.md), [scripting](scripting.md)). The C holds no dancer- or stage-specific rule; such a rule is a trait in a data file ([PORTABILITY.md](../../.claude/docs/engine/PORTABILITY.md "Traits instead of id tests")).

## Module map

`engine/src/` has thirteen directories. `util/` depends on nothing, and `gfx/` includes only `util/`, `format/` and the light state in `model/light.h`; the program in `app/` ties the rest together.

| Directory | Role | Main files |
|---|---|---|
| `util/` | shared primitives: the fixed-width types, the little-endian accessors `rd16` / `rd32` / `wr16` / `wr32`, the allocator wrappers and heap tuning, logging, matrix and angle maths (4096 units a turn), the worker thread pool, the frame-pacing deadline, the questions about the machine, write sinks with an FNV-1a hash, a slow-drive simulator for tests | `bust_a_groove.[ch]`, `machine.h`, `math.[ch]`, `pool.[ch]`, `pace.h`, `sink.[ch]`, `slow_io.[ch]` |
| `format/` | the disc and its formats: disc images and ISO 9660, the `DFS_` / `DBI_` / `BPE_` containers, TIM textures, VAB and SEDT sound banks, CD-XA music, STR movies and the MDEC decoder, the disc's language, glTF, the OpenType font reader; the asset layer that resolves logical names (a dancer's mesh, a stage's archive) to files in a tree or entries in a pack and caches open archives | `discimg.c`, `formats.c`, `texture.c`, `sfx.c`, `xa.c`, `music.c`, `str.c`, `mdec.c`, `assets.c`, `lang.c`, `gltf.c`, `font*.c` |
| `model/` | the dancers and stages as models: the node stream and meshes, the clip codec and posing, the stage model and its camera path, the palette cycling and texel moves, the horizon panorama, the floor tiles, the dancers' vertex lighting, the shadow node lists, the hand swaps, glTF dancers and meshes | `model.c`, `stage.c`, `stage_anim.c`, `panorama.c`, `floor_tiles.c`, `light.c`, `shadow_nodes.c`, `hand_swaps.c`, `dancer_gltf.c`, `mesh_gltf.c` |
| `game/` | the rules as pure logic, with no drawing and no device: the executable's tables, the beat clock and charts, the pad matcher, scoring, turns, the computer opponent, the opponent ladder, attacks and effects, the camera director, the crowd and the music fade, the sound-cue interface, the roster and the clear record, the front end's screens and intros, the pause, the editions' address maps | `exe.c`, `tables.c`, `beat.c`, `chart.c`, `matcher.c`, `scoring.c`, `turn.c`, `ai.c`, `ladder.c`, `attack.c`, `fx.c`, `camdir.c`, `cue.c`, `roster.c`, `records.c`, `frontend.c`, `pause.c`, `region.c` |
| `gfx/` | the renderer: the polygon and texture interface, the cull, the sort, the flat layer, the software rasteriser and its threads, the OpenGL back end (3.3 core, ES 3.0, ES 2.0) and the Vulkan 1.3 back end with their shaders, the fixed-function pipeline for a chip without shaders | `gfx.c`, `gfx_gl.c`, `gfx_vk.c`, `ff.c` (with `ff_screen.c` and `ff_place.h`, what a chip's driver takes from the layer, and `mesh_soft.c`, the meshes' transform on the processor), `gpu_draw.c` (the frame being made, `bust_gpu_frame`, which both GPU back ends embed: what the polygons, rectangles, mesh faces and layers become before a graphics API sees them, and the atlas's shelves), `texels.c`, `vk/*.vert`, `vk/*.frag`, `mesh_glsl.h` |
| `script/` | the content runtime: the Lua state, the `.bdat` reader, the content registries, the one host of stage and effect behaviours, the retained objects scripts draw through, the script API, the menus and pages, the layouts, the rule tables, the disc descriptors, custom stages, mods and their checker, automation, the script profiler | `script.c`, `bdat.c`, `content.c`, `host.c`, `stage_script.c`, `effect.c`, `objects.c`, `api.c`, `menu.c`, `page.c`, `layout.c`, `rules.c`, `disc_params.c`, `custom_stage.c`, `mod_files.c`, `mod_check.c`, `auto.c` |
| `extract/` | the extractor: reads the disc and its executable and writes the content root; computes what the overlays build in code by running it in `emu/` | `extract.c`, `extract_floor.c`, `extract_dancer.c`, `extract_lights.c`, `extract_tables.c`, `extract_ui.c` |
| `emu/` | a MIPS R3000A interpreter and an overlay loader: runs a stage's, a dancer's or a front-end overlay's own function on a blank machine at extraction time, with calls into the executable stubbed or run natively | `mips.c`, `overlay.c` |
| `pack/` | the asset pack (`.bustpak`) reader and writer, and the codecs it uses: inflate and deflate, PNG, JPEG, FLAC, CRC-32, the zip reader for mods | `pack.c`, `inflate.c`, `deflate.c`, `png.c`, `jpeg.c`, `flac.c`, `zip.c`, `texture_png.c` |
| `platform/` | SDL3: the window and its GL or Vulkan surface, the present, the audio device, the controllers and touch, the clock and the frame wait; the Android and iOS start-up; the debug control socket and watchdog | `sdl.c`, `pad.c`, `android.c`, `ios.c`, `debugd.c` |
| `net/` | netplay: sockets, the session and its input synchronisation's transport, finding the other player (LAN, Bluetooth, DHT, a rendezvous server), port forwarding ([netplay](netplay.md)) | `session.c`, `link.c`, `discover.c`, `dht.c`, `rendezvous.c`, `portmap.c`, `sock.c` |
| `cheevos/` | RetroAchievements: the rcheevos client, the console memory it is served and its HTTP requests ([retroachievements](retroachievements.md)) | `cheevos.c`, `cheevos_http.c` |
| `app/` | the program: the main loop, the battle loop and the round's setup, the run, the round loader, the scene, the projection and the camera, the screens (front end drawing, option pages, settings, slots, practice, Dance View, credits, loading page, movies), the HUD, the settings and save slots, the mixer, the fonts and icons, the debug console, the first-start disc window, the machine's graphics chip as the loop drives it | `main.c`, `chip.c`, `battle.c`, `battle_setup.c`, `run.c`, `round_loader.c`, `scene.c`, `projection.c`, `camera.c`, `clip.c`, `view.c`, `frontend_draw.c`, `hud.c`, `settings.c`, `slots.c`, `mixer.c`, `fmv.c`, `console.c`, `disc_setup.c` |

A machine that is not a desktop computer has a folder of its own in `engine/ports/` (`android/`, `ios/`, `psp/`), with its build, its packaging and its answers to the questions the shared code asks about a machine (`util/machine.h`). Shared code asks those questions instead of naming a machine. [Porting](porting.md) describes this platform layer and how to add a machine.

Beside `src/`, `engine/scripts/` holds the engine's own content (data tables, menus, layouts, translations, stage and effect scripts, shader effects, automation scripts) and ships with the program.

## The program's boot

`app/main.c` holds the program's state in one static `app` and runs it in steps; each returns either "go on" or an exit code.

| Step | What it does |
|---|---|
| command line | the options into `app`; the mod tools (`--pack-mod`, `--install-mod`) end here |
| `boot_content` | finds the engine's scripts and fonts beside the program; resolves the disc (named, remembered in `<data dir>/last_disc`, or asked for in the first-start window); runs the export modes that only read the disc; chooses the language; opens the assets (tree, pack, or both) and detects the edition; loads the mods' files and the content root, extracting it first when it is missing or out of date; loads the translations and the automation script |
| `boot_game` | the save slots and the settings with the command line's choices over them; the renderer, the scene, the projection and the camera; the run and, for `--battle` and headless runs only, its first round; the front end's art |
| `boot_window` | the window and its renderer back end, the controllers, the audio device, the screens' modes, and the modes a flag opens directly (`--credits`, `--dview`) |

Under the front end no round is loaded at boot: every round, the title's demonstration included, loads behind its own loading page when it is asked for.

## The main loop

The loop runs one **pass** per drawn picture. A pass has five parts, in this order:

| Part | What it does |
|---|---|
| `loop_pace` | waits for the draw's deadline (or, with a graphics chip's driver that counts its screen's blanks, for the pass's blank) and returns how many ticks passed since the last pass; skips the pass when no tick passed, no event came and nothing is drawn between ticks (the window keeps its picture); handles the debug freeze |
| `loop_settings` | applies the settings: the colour, the depth, lighting and fog modes, the picture's shape and filter every pass; on a change flag, the framebuffer's size, the projection, a renderer switch, a language change |
| `loop_draw` | runs and draws one screen: the front end, the credits, the loading page, practice's level select, or a round (`battle_frame`: a battle, practice, the Dance View) |
| `loop_finish` | the notices, the screenshots, the end of a capture run |
| `loop_input` | presents the picture and reads the window's events, the pads and the automation script's presses; hands them to the touch buttons, Esc, the debug keys, the overlays, the run's end, the front end, the modes, the pause and the battle, in that order |

A battle's ticks run inside `loop_draw`, against the pad state the previous pass read, so a pass's draw shows the ticks it ran.

### Ticks and the frame wait

The game's clock is the edition's vertical blank: 49.75 ticks a second on PAL, 59.82 on the NTSC editions ([REGIONS.md](../../.claude/docs/engine/REGIONS.md "The clock")). The draw rate is the player's: the display's refresh, a chosen rate, or uncapped. `bust_platform_wait_frame` (`platform/sdl.c`) paces the draws by whole periods from the last deadline, sleeps to shortly before it and yields for the rest, and counts the ticks from a clock of their own, so the battle advances by the ticks that passed whatever the draw rate. A pass more than a period late moves the deadline to the current time rather than drawing a burst of catch-up frames. `bust_platform_game_fraction` gives the part of a tick that passed beyond the last whole one, which the interpolation below uses. Where the passes are paced by a screen's blanks (a graphics chip's driver that counts them), the ticks are counted as of the last blank the loop waited for, so the passes that run back to back after a show share that blank's ticks.

### The battle's tick and the game frame

`battle_frame` runs the ticks the pass owes, each through `battle_game_frame`:

1. `bust_battle_tick` (`app/battle.c`): the beat clock steps; the gate word is built from the clock and the stage's chart (the beat, the confirm pulse every fourth beat, whose turn it is); the pad sample goes into each player's history ring; on the confirm pulse the turn updates run (the human through the matcher, the computer through its aggression counter) and the scoring handlers apply the move codes; the dancers' clips are tracked; the round's events become sound cues ([BATTLE.md](../../.claude/docs/engine/BATTLE.md)).
2. The stage's tick: the score tier, the background colour, the palette cycling and texel moves, the stage scripts' hooks and the lights' step, the crowd's volume, the music fade, the bonus finale's song.
3. The run's step: when the round is decided, the ladder steps and the next round's load begins, or the run ends ([BATTLE.md](../../.claude/docs/engine/BATTLE.md "A run in the engine")).

The original does most of a battle's work once per **game frame** of two ticks: its turn handlers, its dancer controller, its camera director, its stage code and its lights. The engine runs the same work on the same ticks: a dancer command takes effect on an even tick, the placement steps on the even ticks, the camera director, the palette cycling and the stage scripts' `frame` hook run once a game frame, and a stage script's `tick` hook runs every tick. The beat clock follows the song forward only: a clock that falls more than five ticks behind the music (after a stall) is moved to it.

**The heard clock.** In a round's play the ticks a pass runs are set against the music as it reaches the speaker: the song's position at the last audio callback, carried on at the wall clock's pace, less the output latency and a press's input latency, in ticks, plus the intro's wait. A pass whose ticks would put the clock more than a tick past that target runs fewer; one that would leave it more than a tick behind runs one more. The clock never goes back. Captures and headless runs tick on the frame clock alone ([ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md "The heard clock")).

### Drawing between ticks

The game's state moves by whole ticks. Under every graphics type except the two PS1 ones, a round is drawn at the draw's own time, `render_sub` past the last tick, so each picture at the display's rate is a new one. What moves between ticks is drawing only; the game's state, the cues and the values the oracles check stay the ticks':

| What | How it is drawn between ticks |
|---|---|
| the dancers' clips | sampled at the drawn time; the crossfade toward the tick's output follows the original's per-game-frame blend |
| the dancers' placement | from a step's start to its end over the two ticks after it |
| the camera | eye, target and roll glide between the director's last two steps; a step longer than 1000 world units is a cut, shown at once |
| the stage scripts' posed objects and retained sets | from the pose before to the new one over the ticks between them |
| the sparks and the attacks | each game frame also runs the next one ahead on a copy (its own random stream, no cue played), and a draw places each piece between the two |
| hair and cloth | each piece turns from the last step's aim to this one's |
| the lights | blended from the game frame before's to this one's |
| the menus' moves | slides, fades and intros drawn between the last tick's values and this tick's |

The HUD, the palette cycling and the animated textures stay on the ticks: they step by nature.

Under PS1 (ORIGINAL) and PS1 (CUSTOM) a battle shows 30 even pictures a second, as the console's battle picture changes once a game frame. On a 60 Hz edition that is the console's own stepping: a pass on a game frame's second tick is held (nothing drawn, nothing presented). On PAL, whose 25 pictures a second sit unevenly on a 60 Hz display, the PS1 types draw at the drawn time and hold every pass but one in each thirtieth of a second. A machine of one graphics set (the PSP) has no smooth type to choose, so its FRAME RATE decides: 30 keeps these pictures, 60 draws the round at every pass, between the ticks. Where the system grants the processor's clock (the PSP), a clock too low for 60 draws a round at 30 whatever FRAME RATE says, and the other screens keep FRAME RATE. The front end under the PS1 types draws on the ticks, as the console's front end draws every vertical blank ([overlays.md](../../.claude/docs/decomp/overlays.md "The picture's rate")).

### The pause and the hold

The pause runs the original's pause substate: the camera and the stage go on, the beat, the turn handlers, the dancers and the HUD stand. Its tick advances the clock for the camera and the stage only, drawn between ticks as play is. Practice's pause has a third row, MANUAL, which opens the in-game manual over the held round and returns to the pause when it closes; a hint along the bottom of Practice's play names the pause's button and what it offers. The end-of-round prompt freezes the game under it (no tick runs). A retry from the pause, Free Play or practice resets the round in place over the stage and dancers in memory (`bust_setup_reset_round`): the textures as uploaded, the stage's cycling, the scripts' state, each dancer's live state, then the load's own tail. Nothing is read from the disc for it.

### The front end and its screens

The front end follows the original's mode graph ([FrontEnd.md](../../.claude/docs/mechanics/FrontEnd.md)): logos, movies, the title and its demonstration battle, the main menu, the 1P and versus selects, the option pages, the PC settings, the save slots, the credits, the Dance View and practice. Its rules are pure logic in `game/frontend.c`: `bust_fe_tick` takes the buttons pressed this tick and returns what the screen asks for, so the screens' behaviour is testable without drawing. `app/frontend_draw.c` draws them with the disc's own art at positions read from the layout files.

Every list and settings page is a `.bdat` file under `engine/scripts/data/menus/`, drawn by one list component (`script/menu.c`, `script/page.c`); a row's action is a name the C knows (`ladder`, `versus`, `practice`, `page`, `saves`, ...) or a Lua function that answers with one ([MENUS.md](../../.claude/docs/engine/MENUS.md "The list component")). A front-end event is one function in `main.c` (`start_ladder`, `start_free_play`, `start_practice`, `start_versus`, `start_dance_view`, `start_demo`), each of which ends in a round's load.

Two screens teach the game, both the port's own. The **Tutorial** is a mode of practice's select (L1 / R1), opened as Free Play is on the 1P select: the opponent is drawn at the confirm and shown by a roulette, and the round that follows is a Free Play round on the player's own stage in two parts, directed by `app/tutorial.c`. In the first the player dances alone in a free section that never ends: the beat clock repeats the song's whole bars, the music player loops the song between the same two beats with a short crossfade, and the HUD shows only the prompts and practice's beat bar until each lesson brings another part in. In the second the round starts again against the opponent, whose attack, and the player's own, are scripted through the rules' decision points. A lesson stops the round (no game frame runs). In the first part the music plays on, lower, and the round goes on at the next beat that matches the one it stopped on, counted in from three; in the second, where the song's place matters, the mixer holds the song until the lesson ends. Its text is drawn over the HUD (`app/tutorial_draw.c`) until the button it asks for is pressed ([TUTORIAL.md](../../.claude/docs/engine/TUTORIAL.md)). The **manual** is a booklet under EXTRA (`app/manual_screen.c`): sections as tabs, pages turned by the pad, a swipe or the pointer, its text and figures listed in `engine/scripts/data/manual.bdat` and its pictures drawn from the player's disc ([MENUS.md "The manual"](../../.claude/docs/engine/MENUS.md)).

The screens are laid out by the engine's own container tree (`app/ui_tree.[ch]`, [MENUS.md "The layout tree"](../../.claude/docs/engine/MENUS.md)). A screen declares its boxes each frame it draws, as a tree: rows and columns with padding and gaps, widths and heights that are fixed, follow their content, follow the widest of a set, or fill the room left, alignments, and boxes floating at an anchor of their parent or of the frame. One call measures the tree from its leaves up and arranges it from its root down, in integer units with every rounding stated, so a screen moved onto it keeps the original's pixels. The drawing then reads each box's place. A move after the layout (an intro's slide, a shake) is carried by everything inside the box. On the tree: the bottom bar, APPLY, the tabs, the help, the legend, the lists' rows and their contents, the title, the main menu, the 1P and versus selects, and the pause with its dialogs. An original screen is the frame with the 512 composition centred in it: the shake moves the composition, an intro's slide moves its piece. A settings page's Lua style declares its rows on the same tree through `bust.ui.open`, `leaf`, `close`, `layout` and `box`. The engine keeps what a style's function asked and drew for a row and draws the row from that on the following frames; the function runs again when the row's fields or one of the answers change, so a page at rest and a scrolling list are drawn with no script running ([MENUS.md "Kept rows"](../../.claude/docs/engine/MENUS.md)).

The screens' art (the title, the logos, the selects, the credits) is loaded as one part, released when a round starts loading and loaded again before the next front-end screen draws. The fonts and the list pieces stay, since the in-battle menus use them.

## From the disc to the screen

```
 disc image ──(discimg: once)──> disc tree ─┐
 .bustpak ──────────────────────────────────┤
                                            ▼
                         format/assets: logical names, archive cache
                            │                        │
          extract/ + emu/   │                        │  round loader thread:
          (once per build)  ▼                        ▼  archives and song read ahead
                   content root (.bdat)        stage, dancers, textures, sounds
                            │                        │  (built on the main thread)
          script/bdat.c,    ▼                        ▼
          content.c   registries ───────> app/battle_setup: the round
                                                     │
                                game/ rules, per tick│
                                                     ▼
                              app/scene: pose, place, camera, emit
                                                     │  projection
                                                     ▼
                              gfx/gfx.c: cull, sort, flat layer
                                                     │
                        software rasteriser │ OpenGL │ Vulkan
                                                     │
                                         platform/sdl.c: present
```

### Assets

`format/assets.c` opens a disc tree, a pack, or both (a file is looked up in the tree first, then in the pack), and resolves logical names to files: a dancer's mesh and texture archives by side and costume, a stage's archive, the front end's archives. An opened archive stays in a cache of up to 192 archives until it is released. Every read goes through the little-endian accessors, never a cast of a byte buffer. A pack keeps only its table of contents in memory and fetches an entry (seek, read, inflate, CRC check) when asked; its reads are thread-safe.

### Extraction

`bust_content_ensure_default` (`script/content.c`) finds the content root: `$BUST_SCRIPTS`, else the `scripts/<tree>` sibling of a tree inside a `disc` or `discs` directory, else `<tree>/../scripts`; an image's content goes to `<data dir>/scripts/<image name>/`. When the root is missing, holds another version or another edition, `bust_content_extract` (`extract/extract.c`) writes it from the disc: the executable's tables through the engine's EXE reader (every address translated to the edition's with `bust_ra`), the overlays' built tables by running their code in `emu/` ([CONTENT.md](../../.claude/docs/engine/CONTENT.md "Extraction")). A pack carries its content root and is unpacked instead. A language not yet extracted extracts only its part.

### Content registries

`bust_content_load` reads the content root, the engine's own `engine/scripts/data/` files and the enabled mods' files, in layers, into C structures: the stages (charts, floors, lights, sound banks, behaviours, traits), the dancers (costume files, rig, hand swaps, shadow lists, blinks, effects, traits), the rule tables, the move-to-clip tables, the song table, the front end's fonts and pages. This happens once at start and again on a language change; a generation counter tells the structures built from the registry when to rebuild. The battle and the camera director read the rules from the registries, never from the executable. A malformed dancer or stage stops at most its own round.

### The round's load

Every round's load goes one way (`main.c` `round_load_begin`), whatever asked for it:

1. One black frame, then the loading page: the announcer's page for a ladder, Free Play, versus or demonstration round, a plain page for practice and the Dance View.
2. The round loader thread (`app/round_loader.c`) reads the round's archives ahead (the stage's, each dancer's mesh and texture archives, the shared battle archives) into the pack's read-ahead store or the system's cache, and reads the song's sectors. The announcer's and both dancers' voice banks load for the page, which plays the name lines from a player of its own.
3. The renderer starts its share: the Vulkan back end compiles the mesh pipelines on a thread of its own.
4. When the page's own time, the loader's reads and the renderer's share are all done, the main thread builds the round from memory (`bust_setup_load_round`): it frees the previous round's stage, dancers, textures and sound banks, loads the new ones, uploads the textures, and starts the song with the frame clock reset, so no load time counts as game time.
5. The page covers the round's first 4 ticks (80 ms), its clock and song running: the HUD comes up two game frames into a round, and the dancers settle into their idle before it. When the page goes, the stage, the dancers and the HUD are there together.

There is no fixed wait: the page stays up as long as the announcer speaks or the reads last, whichever is longer. Work a round's first frames would otherwise stall on belongs to this load. See [content](content.md) for what a round reads.

### The scene

`app/scene.c` turns the round into primitives each draw. The transform chain is `world = projection input x camera x placement x local`, applied outermost last ([Rendering.md](../../.claude/docs/Rendering.md)). In order, a draw emits:

1. the sky's horizon panorama, in screen space, at the farthest depth;
2. the stage mesh, its nodes at their disc pose with the stage scripts' poses applied (hinges, turns, set worlds, hidden nodes);
3. the floor, a world-space plane under the view matrix alone, each tile's corners projected once;
4. the dancers, then their companions, posed and placed, and their planar shadows;
5. the effects and the attacks; the scripts' retained objects are drawn after the floor or after the scene, as each set asks.

Faces are lit per corner in the original's integers from the stage's light set and its retargets (`model/light.c`): the stage's faces by its first light, the dancers' under the ORIGINAL or the SOFT light model, with the depth cue.

**The projection** (`app/projection.c`) maps a vertex to a screen position and a 16-bit depth that grows with distance. Three implementations: the original's GTE arithmetic in integers (the reciprocal divide, the saturation; every vertex on a whole pixel), the same transforms in floating point with a near-plane clip (`app/clip.c`) and perspective-correct texturing, and a plain perspective divide. The renderer never projects; it receives screen coordinates and a depth.

**The GPU meshes.** Under every type but the PS1 ones, with OpenGL 3.3, ES 3.0 or Vulkan, the mesh pass moves to the GPU: a mesh's faces are uploaded once as records the vertex shader reads by the vertex's number, each frame gives each node's matrix, light matrix and depth cue, and one vertex shader (`gfx/vk/mesh.vert`, shared by both back ends) does the original's integer projection or the float one, the lighting and the back-face and size tests. The CPU keeps each face's ordering-table bucket, so the painter's order is unchanged. The picture is the CPU pass's.

### The renderer

`gfx/gfx.c` is the front of every renderer: `bust_gfx_begin`, `bust_gfx_submit` for each polygon, `bust_gfx_end`. Before the split into back ends it drops polygons outside the drawing space, applies the console's size limit, and either sorts the polygons far to near (a stable radix sort by depth, the original's painter's order) or leaves the order to a depth buffer, so every back end sees the same stream. Between `bust_gfx_flat_begin` and the frame's end, 2D parts (the HUD, the menus, the prompts, the loading page) go to the **flat layer**, drawn at the output's resolution whatever the 3D picture's (under every type but the PS1 ones, and not with the console's 15-bit colour) ([ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md "The flat layer")).

- The **software rasteriser** cuts the frame into bands of rows that the worker pool's threads draw in parallel, each band drawing the whole list in order, so the output is bit-identical at any thread count.
- The **OpenGL back end** packs the indexed textures into one atlas of index planes and one of palette rows, so a frame's opaque polygons draw in a few batches.
- The **Vulkan back end** follows the OpenGL back end item for item and draws the same pixels ([VULKAN.md](../../.claude/docs/engine/VULKAN.md)).

`platform/sdl.c` presents the picture into the window at the picture's rectangle (fit or stretch, nearest or linear). [Rendering](rendering.md) covers the back ends, the depth modes, the colour and the shader effects.

### Sound

Every battle sound is a cue (`game/cue.c` `bust_cue_play`): the battle's events, the reactions on the third beat of the bar, the announcer, the crowd. The cue sink routes a cue to the round's sound players, which start voices in the mixer (`app/mixer.c`, 24 voices, as the console's sound chip). A clip of a sound bank goes to its voice as the disc stores it, in ADPCM blocks, and the voice decodes each block when it reaches it, so starting a sound costs the game's thread a copy of the blocks and nothing more. The music player (`format/music.c`) decodes the song a few seconds at a time into a ring buffer. The platform's audio callback mixes the voices and pulls the music from that ring, resampled by linear interpolation to the device's rate. The mix is integer arithmetic throughout: a read position is a whole source frame and a 32-bit fraction, stepped by the ratio of the two rates in the same units, so its precision does not depend on how long a sound is and a processor without floating point mixes at no extra cost ([Audio.md](../../.claude/docs/formats/Audio.md), [Cues.md](../../.claude/docs/mechanics/Cues.md)).

## Threading

The game runs on one thread. Other threads do work with a fixed hand-over point:

| Thread | Work | Hand-over |
|---|---|---|
| main | the loop: input, the ticks, the scripts, the scene, the renderer's submissions, every GL call, the Vulkan calls but the submissions, texture uploads, the round's build | |
| audio (SDL's callback) | the mixer: the voices and the music's decode from its ring | the mixer's lock; the callback records the music's position and time for the heard clock |
| round loader (SDL thread) | the round's archives and song read ahead while the loading page draws | an atomic `done` flag; the main thread builds the round when it is set |
| worker pool (`util/pool.c`) | the software rasteriser's bands; the mesh pass's pieces on a slow processor (up to four threads, the caller among them) | the caller takes jobs too and returns when all are done; the result is the one a single thread makes |
| song reader (`format/music.c`) | the song's sectors, read and made ahead of the audio callback | the source's lock; the sectors made ahead |
| movie reader (`format/str.c`) | a movie's sectors, a window at a time | the windows, filled before the frames are decoded from them |
| save writer (`app/slots.c`) | the save files written while the game runs | joined before anything else reads or writes the save folder |
| texture upscaling (`util/jobs.c`) | the upscaled planes of the stage's and dancers' textures | finished work taken back by the main thread |
| Vulkan submit | the frame's submissions and presents (`BUST_VK_THREAD=0` makes them on the main thread) | a queue; the main thread waits before it touches what a posted submission uses |
| shader compile (`app/shaders.c`) | shader effects built without holding the frame | taken by the main thread when ready |
| network helpers | port mapping, the DHT's bootstrap names, the RetroAchievements requests | results read by the main loop |
| Vulkan pipelines | the mesh pipelines compiled during a round's load; a variant first asked for mid-round, one at a time | the warm-up is joined before the round is built; a late pipeline is taken when ready |
| import | the mobile ports' game-data import: an image extracted and packed, or a pack copied | a status read each pass |
| debug (`platform/debugd.c`) | the control socket and the stall watchdog, in debug builds or with `--console` | commands run on the main loop |

On Android the engine's `main` runs on a thread of its own with a larger stack.

## Memory

### Ownership

State is owned in three tiers, so a round can be reloaded without rebuilding the run and a frame never loads anything:

| Tier | Owner | Holds |
|---|---|---|
| per run | `app/run.c`, `game/ladder.c`, `game/records.c`, the slot | the human's dancer, the difficulty, the ladder row and cursor, the computer's counter, the score totals, the clear record, the random-number state (never reseeded between rounds) |
| per round | `app/battle.c`, `app/battle_setup.c` | the beat clock, the chart, the rules' context (scores, gauges, player states, pad histories), the loaded stage with its textures and sound banks, the two dancers (mesh, clips, textures, costume), the camera path's playhead |
| per frame | `app/main.c` | the pad sample, the ticks, the pose, the camera step, the draw |

The scene's projection, its camera implementation and the renderer belong to the program; everything a round owns is freed and loaded again by the next round's load, so memory does not grow along the ladder.

### What keeps it low

- **Archives are released by round.** A mark is taken before a round's loads; once the round's stage and dancers are unloaded, the archives opened since the mark are released. A holder of pointers into an archive (the round's stage, each dancer's model archive) takes a keep count, and a kept archive survives a release until it is given back. An archive opened only to copy something out (a stage script's disc parameters, the select's and the announcer's sound banks) is released at once.
- **The front end's art is released during a round** and loaded again for the next front-end screen.
- **Sound banks stay compressed.** A clip keeps its source (the disc's ADPCM or a pack's FLAC) and is measured at load. An ADPCM clip is decoded by its voice in the mixer as it plays; a FLAC clip is decoded when it starts.
- **The music holds one song.** From a tree, only the song's own sectors of its interleaved XA file; from a pack, the song is read a chunk at a time as it plays, and a thread of the song's own makes its sectors ahead of the audio callback (`.claude/docs/engine/DISTRIBUTION.md` "Sectors, the songs' sound and the movies' frames"). While a round's song plays, the finale's is opened behind it once the player's score and level would bring the finale (`bust_music_prepare_streamed`), so that its first sectors are made before its start; a round that never gets there holds one song.
- **A movie holds three seconds of itself.** A movie is read as it plays: a thread of its own reads a second of sectors at a time (a chunk of a pack's entry, unpacked there, or a tree's file) into one of three windows, the frames are decoded from them one by one, and the mixer's voice decodes the sound's sectors as it reaches them. Each picture is decoded straight into the plane of the texture that shows it. A picture that would reach the screen more than half a picture's time late is left out, so a slow machine keeps to the movie's sound (`.claude/docs/engine/ARCHITECTURE.md` "Movies").
- **A texture the GPU holds is not kept twice.** Under OpenGL and Vulkan a texture plane unread for two frames is given up and fetched back from the GPU if anything reads or writes it; a texture written often stays whole. The palettes stay in memory.
- **The atlas grows with what it holds,** from 4096 x 1024 index texels and 512 palette rows up to 4096 x 3072 and 2048, during a load.
- **GPU-only images are made only when needed.** The last frame's image (for a stage that shows the previous picture as a texture) is freed after 120 frames without use; the Vulkan depth and stencil are a transient attachment, lazily allocated where the device offers it.
- **The software picture is not touched under a GPU back end.** It comes zeroed from the allocator, so its pages cost nothing until written.
- **Large blocks go back to the system.** `bust_heap_setup` fixes the threshold above which a block is mapped on its own at 128 KB, so a load's archives and decoders' buffers leave the heap when freed. The PSP has no paged memory, so its port keeps blocks of 4 KB and more in a part of the heap of their own (`util/bigheap.h`): small blocks that stay cannot split the space the large ones leave.
- **Lua does not churn.** The hooks' context tables are updated in place, the state has a small-block pool and uses the generational collector, and the draw primitives take positional arguments. A round's load ends with a whole collection, and the round's hooks allocate nothing while it plays, so the collector does no whole pass in play.
- **Sparse and shared copies.** The battle's copy of the move lists keeps only the pages that hold something; a clip's curves are one block; the attacks' look-ahead copies the dancers' pose state, not their meshes.

[RESOURCES.md](../../.claude/docs/engine/RESOURCES.md) lists every mechanism with the code that implements it.

## Budgets

The engine keeps four budgets with the original assets (no mods, no custom shaders). Past one of them something is wasted or leaking.

| Resource | Budget |
|---|---|
| CPU | the GPU does the rendering work; the CPU keeps only what must run there or what it does better (the rules, the scripts, the sort); per-vertex, per-face and per-pixel work belongs to the GPU, and a frame bound by the CPU on a GPU back end is a fault to find |
| GPU | at PS1 (ORIGINAL) settings a frame costs about what the console's did, plus what the engine adds (Lua); a higher resolution or colour depth runs as fast as the hardware allows |
| memory | under 100 MB for what the engine itself holds, RAM and VRAM together; over 50 MB is already suspect; the graphics driver's own libraries and heap are not counted unless the engine's calls inflate them |
| storage | a load under 1 s, read in one sequential read per asset or per round's group of assets, off the main thread; only songs and movies stream; writes only for settings, saves and graphics caches, and seldom; a pack of the original assets under 500 MB |

What the engine does to stay within them:

- **Reads.** After a round's load nothing more is read from a tree; a pack's song is read a chunk at a time, fetched ahead by the system. A tree's song file is read in order in large blocks rather than sought sector by sector.
- **Writes.** The settings, the slot in use and the `last` marker are written through a temporary file and a rename. The autosave hashes what it would write and writes nothing when the files already hold it. A save made while the game runs (a round's end, a changed setting) is written by a thread of its own: the game's thread copies the bytes of every file, the thread writes them in the same order and through the same steps as a save made in place, and anything that reads or writes the save folder waits for it first. Each slot write also writes the slot's autosave copy (`slotN.bin.autosave`, with its `.keys`), which the next start checks the slot against (below).
- **The mark.** While the save folder is read or written, and for half a second after, every screen shows the save's icon from the disc with its brightness pulsing (a plain card where there is no disc art), always at the same place: the top right, under the frame-rate line. It is the same on every platform (`app/save_mark.c`).
- **CPU.** Repeated pictures are not redrawn; the frame wait sleeps instead of spinning; the mesh pass runs on the GPU under the non-PS1 types; polygons outside the picture stop before lighting; the stage scripts' per-tick objects are retained and drawn without running Lua in the draw.
- **GPU.** The fragment shaders do only what differs from pixel to pixel; on tile-based GPUs the frame is ordered so that solid polygons are shaded once and hide what lies behind them, and each image gets as few passes as the frame needs.

A benchmark of a change reports all four beside the resolution (CPU use, GPU use, memory in RAM and VRAM, storage reads and writes) and keeps the pixels identical unless the change is meant to alter them. `BUST_TIMING_LOG=1` prints the frame's timings, draw calls and the clock once a second ([testing](testing.md)).
