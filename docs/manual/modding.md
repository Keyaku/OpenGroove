# Modding

A mod adds to the game or changes it without touching the engine or the disc: a stage of its own, a dancer built from a glTF model, a replaced data table, a script, a texture, a sound, a name. This page describes what a mod is, what it can bring, the example mod that ships with the engine, how a mod is checked and packed, and the rules a mod follows.

The data files, the Lua runtime and the stage and dancer formats are described in [content.md](content.md) and [scripting.md](scripting.md). The research record behind them is [CONTENT.md](../../.claude/docs/engine/CONTENT.md) (sections "Mods", "Custom stages", "glTF dancers"), [STAGES.md](../../.claude/docs/engine/STAGES.md) and [MODDING.md](../../.claude/docs/engine/MODDING.md).

## What a mod is

A mod is a folder under the mods directory with a `mod.bdat` at its top, or the same files packed in one `.zip` file placed there.

- The mods directory is `<config>/mods/`, where `<config>` is the engine's configuration directory (`$XDG_CONFIG_HOME/bust_a_groove`, by default `~/.config/bust_a_groove` on Linux and macOS and `%APPDATA%\bust_a_groove` on Windows). `BUST_MODS=<dir>` names another directory for one run.
- A `.zip` holds its files at the archive's top or under a single top directory. The engine unpacks it once under `<data>/mods/<name>/` and again whenever the archive's size or time changes. Only stored and deflated entries are read, each checked against its CRC-32. An archive with an absolute path, a drive letter, a `.` or `..` part or a backslash in an entry name, with an entry over 256 MiB or with more than 1 GiB in all is refused whole, before anything is written.
- Up to 16 mods load at once. `mod.bdat` gives the mod's `name`, `version`, optional `order` (a higher number loads later and wins; ties go by directory name) and `enabled = false` to switch it off. When several mods define the same thing, the one that loads last wins.

The mod's files sit at the same paths the engine's own scripts use (`engine/scripts/`). A file of the mod replaces the engine's file at that path as a whole: there is no merging, so the file in the mod is exactly what runs. A mod's Lua modules are found before the engine's on the scripts' path.

## What a mod can bring

| It brings | Where | Notes |
|---|---|---|
| A stage of its own | `custom_stages.lua`, a `data` `.bdat`, geometry | No disc stage behind it. Needs a chart; runs without any disc data. Up to eight custom stages across all mods, after the twelve of the disc |
| A stage's geometry | `geometry` (a Lua function that returns nodes and faces) or `mesh` (a `.glb`) | A `.glb` set plays its own animations on the battle clock; its named nodes can be posed by a script |
| A stage's pictures | `images` (PNG or JPEG) | A face names one by its place in the list; a floor or a panorama slot takes image k as `tim = -1 - k` |
| A stage's music | `music`: a FLAC or WAV beside the definition, or `"@chart"` | `"@chart"` has the engine play its own track on the chart's beats. A custom song's tempo and first-beat second go in `[chart]` |
| A stage's behaviour | `behaviours` entries naming Lua modules under `stages/` | Run every tick; draw through retained objects, so no Lua runs in a draw, or from a `draw` / `late_draw` hook with `bust.immediate` for what no set kind holds or what moves on its own |
| A stage's sounds | `sounds`: FLAC or WAV files by cue id | |
| A stage's camera | `camera`: path sections in engine units, or a camera hook in a behaviour | Section 0 is the intro |
| A layer over a disc stage | `data/stages/<code>.bdat`, or a definition with the disc stage's code | Replaces parts of that stage |
| A dancer from a model | `data/roster.bdat`, `data/dancers/<code>.bdat`, a `.glb` | The skeleton is the rig and the animations fill the 84 clip slots. A slot without an animation plays a stand-in, so a model with an idle and a few moves already dances |
| A dancer's voices | `[sounds: cue file volume]` in the dancer's file | Up to 24 FLAC or WAV files, by cue id |
| Names | `data/names.bdat` (`[dancers: code name]`, `[songs: code title]`) or `name` in a dancer's file | Names come from the disc or from a mod, never from the engine's repository |
| Data overrides | `data/*.bdat`, `data/menus/`, `data/ladder.bdat`, `data/select_order.bdat` | A replaced file stands whole. The ladder file puts a custom dancer in the story |
| Scripts | `stages/` and `effects/` modules | Found before the engine's modules of the same name |
| Textures | `textures/<archive path>/<entry>.png` | An RGBA PNG, or `<entry>.pal.png` for an indexed one. A replacement of another size than the original, or one that does not decode, is reported and not used |
| Shader effects | `shaders/<id>.lua`, the GLSL files they name, their Vulkan builds (`<id>.spv`) | `--pack-mod` builds the Vulkan files |
| Settings of its own | `data/settings.bdat` | Kept by the engine, read by the mod's Lua with `bust.settings.get` |
| Rows on a settings page | `data/menus/extend/<page>.bdat` | Added to the page, beside other mods' rows; a row's Lua module may list, lock and name it |
| A settings page's style | `styles/<name>.lua` | A Lua function a widget, drawing a row through `bust.ui`. The engine keeps a row's drawing and calls the function again only when the row or an answer of `bust.ui` changes, so the drawing must depend on nothing else ([MENUS.md "Kept rows"](../../.claude/docs/engine/MENUS.md)) |
| Sounds for the menus and the battle | `data/sound_files.bdat`, `data/song_files.bdat` | Used where the disc's own bank or song is missing |
| Icons, art sets, translations | `assets/`, `lang/` | |
| A save slot's completion figure | `completion.lua` | A function returning 0..100, or nil to use the built-in formula |

A mod cannot replace the generated content, the disc's meshes, the original clips or the original sound banks. It can add to them.

Limits worth knowing before building:

- **Keep faces small.** A polygon more than 1023 pixels wide or 511 tall on screen is not drawn, as on the console. A long bed or rail is a row of short pieces, not one quad.
- A dancer's rig has at most 128 joints, its mesh at most 65536 vertices and up to 16 base-colour textures.
- A custom stage's `.glb` mesh is drawn on the float projection chain. Under the original camera's integer chain a stage without the disc's transforms would draw as a single point.

## The example mod: Rail Ride

`engine/examples/rail_ride/` is a complete stage of its own built from nothing on the disc: a ride along three rail tracks whose speed climbs through three phases of its chart. It needs no disc data to load.

```
rail_ride/
	mod.bdat                 who made it, and from what
	custom_stages.lua        the stage's definition
	stage.bdat               its numbers: the chart, the lights, the background
	stages/rail/set.lua      its geometry
	stages/rail/show.lua     its behaviour
```

To try it from a checkout:

```sh
BUST_MODS=engine/examples ./build/bust_a_groove --disc <disc> --stage RAIL --battle
```

or copy the `rail_ride/` folder into the mods directory and pick RAIL RIDE in the versus stage select.

| File | What it does |
|---|---|
| `mod.bdat` | `[mod]` with `name`, `version`, `author`, `license`, `url`, and `[credits: what who license]`, one row per work the mod contains. The engine prints the mod and its rows when it starts |
| `custom_stages.lua` | Returns a table of stage definitions by code. `RAIL` has no `base`, so it is a stage of its own: `name`, `data = "stage.bdat"`, `music = "@chart"`, a `geometry` function, one `camera` section, one behaviour entry with its parameters |
| `stage.bdat` | `[stage]` (shadows, master volume, song title), `[chart]` (tempo and first beat), `[sections: turn beats name]` (the round, section by section), `[lights]`, `[tables] clear_colours` and `[module] clear_fade` for the background |
| `stages/rail/set.lua` | Builds nodes and faces in engine units, Y up; the dancers stand at x -784 and +784, z 0. The bed and the rails are one node that never moves; the cart and three balls are nodes of their own so the show can place them. The bed and rails are rows of 600-unit pieces |
| `stages/rail/show.lua` | A behaviour module with `init` and `tick` |

The credit block:

```
[mod]
name = "Rail Ride"
version = 1
author = "The OpenGroove contributors"
license = "MIT"
url = "https://github.com/Keyaku/OpenGroove"

[credits: what who license]
"Set, show and chart"  "The OpenGroove contributors"  "MIT"
"Music"                "Generated by the engine on the chart (@chart)"  "-"
```

The chart is authored as a tempo and named sections. Each section row is whose turn it is (`free`: both dance; `p1` and `p2`: that player's solo), its length in beats and a name:

```
[chart]
bpm = 140
first_beat = 5.0

[sections: turn beats name]
free 16 tunnel
p1   16 tunnel
p2   16 tunnel
free 16 tunnel
p1   16 open
p2   16 open
free 32 open
p1    8 rush
```

The section names are the stage's own phases. The show reads the current one as `ctx.section_name`.

`show.lua` does six things, each a pattern to reuse:

- **Phases from the chart.** The ride's speed eases toward the current phase's speed, and the distance ridden is its running sum. `bust.stage.chart()` in `init` finds the beat the rush starts on.
- **A retained set for what holds still.** The backdrop is a set of colour quads (`bust.scene.quads(n, { style = "colour" })`, then `quad` and `quad_colours`), written in `init` and again only while the phase changes. The engine draws it in every draw with no script running.
- **A draw hook for what moves on its own.** Nothing travels. `draw(self, ctx)` draws the sleepers, the tunnel's ribs and the posts with `bust.immediate.colour_quad` at places taken from the distance ridden up to that draw (`ctx.sub` is the draw's place between two ticks), modulo their spacing, so they slide at the display's rate. Far things pass at a fraction of the speed. The hook runs in every draw and keeps its corner tables, so it allocates nothing.
- **A late draw for what goes over the scene.** In the rush, `late_draw(self, ctx)` draws thin streaks over the dancers with `bust.immediate.screen_poly`.
- **A dancer on a platform.** `bust.mesh.set(node, { t, rot, scale })` places the cart, and `bust.dancer.offset(1, x, y, z)` moves player 1's drawn place by the same amount, so the dancer stands on the deck and rattles with it. The offset changes only where the dancer is drawn: the battle's own position (the camera director's aim, the attacks' targets) does not move, so keep it small.
- **Props on the beat.** The balls are hidden with `bust.mesh.hide` until the rush, then placed every tick along the back track with a hop whose phase is the beat's.

A behaviour also sees `ctx.turn`, `ctx.tier` (the score tier), `ctx.scores` and `ctx.dancers`, so a show can react to the round. A behaviour with a `camera(self, ctx)` function places the camera itself; a stage without disc data needs this, since the disc's director has no cuts to take from it.

A dancer in a mod follows the same layout:

```
data/roster.bdat            [dancers: code base]
                            MINE -
data/dancers/mine.bdat      [dancer]
                            name = "MINE"
                            stage = FRIE
                            model = ../../mine.glb
                            unit = 25000
                            skinning = smooth
                            [clips: slot animation]
                            WAIT Idle
                            A Step_Left
mine.glb
```

`model` is a glTF binary with a skeleton and animations named after the clip slots (`clipNN`, a slot's label such as `WAIT` or `ATTACK1`, or a `[clips]` row). `unit` is engine model units per glTF unit: a figure modelled in metres takes about 42600 divided by its height. `skinning` is `rigid` (the original's, the default) or `smooth` (blended joints). `stage` names the stage that becomes the dancer's own; `author` credits its maker on its picture in the select. The 84 clip slots and what plays each are listed in [Animations.md](../../.claude/docs/formats/Animations.md) under "Clip names".

## Checking and packing a mod

The engine checks a mod before it is shared. The check walks the mod's files, says what each one is, and follows what the mod's own files name: a roster's dancers to their files, a dancer's `model`, a stage's `data`, `mesh`, `geometry`, `music`, `images`, `sounds`, `select_image`, `camera` and every behaviour's script module. Every `.bdat` is parsed and every `.lua` compiled.

A finding has a weight. An **error** is something a round would fail on or leave out (a missing model, data, mesh or script; a malformed file; a stage of its own without a chart). A **warning** is something the engine goes on without (no music, no camera path, no author, licence or credits, a missing sound or picture). Anything else is information: a file at no path the engine reads and that nothing names is carried but not used. The last line counts them.

| Command | What it does |
|---|---|
| `--check-mod PATH` | Checks a folder or a `.zip` and lists what the mod brings and what is missing. Exit status 1 on an error |
| `--check-model FILE.glb` | Shows the rig the engine makes of a dancer's model (joints, triangles, skins), its animations, and for each of the 84 clip slots the animation it plays or the stand-in. Reports an animation no slot plays. The last line counts the slots that have an animation of their own |
| `--pack-mod DIR [ZIP]` | Checks the folder and, without errors, writes it as `DIR.zip` (its files at the archive's top, deflated when that is smaller, dot files left out). The mod's shader effects are built for Vulkan first so the pack carries their `.spv` files |
| `--install-mod PATH` | Copies a mod into the mods directory: a `.zip` as it is (refused when it has no `mod.bdat` at its top), a folder packed into `<name>.zip` |

```sh
./build/bust_a_groove --check-mod engine/examples/rail_ride
./build/bust_a_groove --check-model body.glb
./build/bust_a_groove --pack-mod engine/examples/rail_ride        # writes rail_ride.zip
./build/bust_a_groove --install-mod rail_ride.zip
```

Installing is also dropping the `.zip` or the folder on the game's window, copying the file into the mods directory, or, on Android, opening or sharing a `.zip` to the app ([platforms.md](platforms.md)). After a drop or an install the mods are read again the next time the title or the main menu is up, so the new stages and dancers appear without a restart; a notice says what was installed, or that the file is not a mod.

The debug console (the key under Esc) has the same operations as `mod check PATH`, `mod pack`, `mod install PATH` and `mod list` (the loaded mods with their authors and credits). Tab completes them. See [testing.md](testing.md) for the console.

While developing, the console's log and the error line show the engine's messages. A script's error names its file and line, and the round goes on without that script. A release build has no console, and its error line is off until EXTRA > DEBUG > ERROR LINE switches it on.

A headless round tests a stage without a window:

```sh
BUST_MODS=engine/examples SDL_AUDIODRIVER=dummy ./build/bust_a_groove --disc <disc> --battle --headless \
	--stage RAIL --frames 2601 --shot-frame 2600 --shot out.png
```

`engine/tests/test_mod_stage.c` is the pattern for a test of a mod: it writes a mod as a `.zip`, loads it without a disc and follows a round tick by tick.

## The rules a mod follows

- **No disc data inside a mod.** A mod holds structure, scripts and the author's own work. Nothing taken from a disc goes in: no images, sounds, models, unpacked containers or decoded media, and no dancer, stage or song names of the game. A mod names its content by its own words and the disc's codes; the disc's names come from the disc at run time.
- **Credit and licence.** `mod.bdat` names the author and licence, and `[credits]` has one row per work the mod contains (a model, a song, a texture set, a script taken from elsewhere), up to 24, with its author and the licence it was shared under. A mod ships only what its licence allows to be passed on.
- **Portable paths.** A path in a definition is relative to the file it is written in. A path in a `.zip` is relative and has no `..` part.
- **Plain values in a custom stage.** A stage of its own has no overlay to read from, so a behaviour's parameters are plain numbers and strings, not disc descriptors.
- **The scripting API.** A mod's Lua calls the `bust.*` functions the engine registers for the hook it runs in, and nothing else: the engine's Lua has no `io`, `os` or `debug` library. The functions, their arguments and the hooks they may be called from are in [scripting.md](scripting.md).
- **One mod per concern.** A custom stage's code or a dancer's code defined by two mods is the winning mod's; give a mod's codes names unlikely to collide, and use `order` when one mod must load after another.
