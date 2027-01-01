# Running the engine

The engine plays the game from the player's own disc. This page covers giving it the disc, what the first run does, where the engine keeps its files, the command line, the settings, asset packs and the environment variables. Building the program is [building.md](building.md).

## Giving it a disc

The engine accepts a disc of the PAL (`SCES_013.13`), NTSC-U (`SCUS_942.63`) or Japanese (`SLPS_012.32`) edition. The edition is read from the boot file on the disc, so no option names it. An image keeps its own extracted tree and content, so several editions can be imported side by side ([REGIONS.md](../../.claude/docs/engine/REGIONS.md)).

| Form | Notes |
|---|---|
| `.cue` with its `.bin` files | The whole game: music, movies and sound. The `.bin` named by the cue must sit beside it. |
| A raw `.bin` | The same, when the dump is one track. |
| A cooked `.iso` | A 2048-byte-sector image. It holds neither the CD-XA music nor the movies, so the game runs without them and the engine says so. |
| A disc tree | The directory that holds `BIN1/`, `DFS1/`, `PLAYER1E/`, `PLAYER2/`, `STAGEE/`, `XA/` and `STR/`. Its `XA/` and `STR/` files must be the raw 2352-byte sectors, which `bustpack extract` writes. |
| An asset pack | A `.bustpak` made from a disc ("Asset packs"). It replaces the disc for the game's data. |

The disc is named with `--disc`, with `$BUST_DISC`, or as a bare path (so dropping a dump on the program works):

```sh
bust_a_groove "Bust a Groove.cue"
bust_a_groove --disc /path/to/disc/tree
```

A run that names no disc uses the one it ran from last. A first start on a desktop that has no disc at all opens the disc window (below). The image formats are in [DiscImage.md](../../.claude/docs/formats/DiscImage.md).

### The first run

An image given on the command line is extracted once, with every language kept, into the data directory: the files go to `<data>/discs/<image name>/`, and a `.extracted` stamp marks the extraction as finished (an interrupted one is redone). The engine then runs from that tree.

Next the engine builds its content: the data tables, the dancers' and stages' descriptions, the floors, the rigs and the language's fonts, which it reads from the disc's files and from the original executable (running the original's overlay code in an interpreter where a table is built by code). The result is the content root. A window says that the content is being extracted; the extraction takes a few seconds. The content is made again when the engine's content version differs from the root's, so the first run of a new build repeats it, and a language not yet extracted adds only its part. [CONTENT.md](../../.claude/docs/engine/CONTENT.md) describes the content and what each extractor writes.

An interactive run records the disc (the tree, or the pack) in `<data>/last_disc`. Later runs with no disc argument use it, and a recorded path that no longer exists is forgotten. Headless runs, runs with `--auto` and runs with `--shot` leave `last_disc` alone.

### The disc window

A desktop start with no disc named and none remembered opens a small window (`--choose-disc` opens it on purpose, and OPTIONS > SYSTEM > GAME DATA > IMPORT GAME DATA does the same). The disc is dropped on the window, or chosen with BROWSE (the system's file dialog). It takes a `.cue`, a `.bin`, an `.iso` or a pack. A list of the discs already imported shows each one's edition and size and whether its data is up to date. A language list at the top right sets the window's and the game's language; on a first start it opens in the system's language where the game has it.

Nothing is asked but the disc. A first start plays in the system's language where the game has it (English otherwise), on every platform; OPTIONS > SYSTEM > LANGUAGE changes it at any time, as the import's progress screen says. The import always makes the smaller pack (the songs and movies through the engine's coders, about 195 MB for PAL); `bustpack --quick` makes a larger one sooner.

The import extracts the image to a temporary tree, packs it into `<data>/packs/<boot file>.bustpak` with a progress bar over the whole work that names its step, removes the tree and starts the program again on the new pack. An edition that is already imported asks first whether to keep the pack or make it again. The window is skipped when a disc or pack is named, with `--headless`, `--auto` and `--shot`, and when `BUST_NO_PICKER` is set. Esc closes it; with `--choose-disc` Esc goes back to the disc played before.

## Where the files are

The engine follows the XDG base directories: the configuration directory holds what the player edits, the data directory what the engine makes, the state directory its log, the cache directory what it can make again when it is gone. Each is `bust_a_groove/` inside `$XDG_CONFIG_HOME`, `$XDG_DATA_HOME`, `$XDG_STATE_HOME` and `$XDG_CACHE_HOME`, with the usual defaults when they are unset. The cache directory's default is each system's own: `~/.cache` on Linux and the BSDs, `~/Library/Caches` on macOS and iOS, `%LOCALAPPDATA%` on Windows, the app's cache directory on Android (emptied by the system's "Clear cache"); a Flatpak's is `~/.var/app/<id>/cache`. Emptying it is always safe.

| What | Where |
|---|---|
| Settings | `<config>/settings.txt` |
| Save slots (six) | `<config>/slot0.bin` to `slot5.bin`, each with a `.keys` file for that slot's key bindings |
| Mods | `<config>/mods/`, or `$BUST_MODS` |
| ENHANCED's renderer measurement | `<config>/renderer_bench.txt` |
| The compiled shader effects (Vulkan) | `<cache>/shader_cache/`, made again when emptied |
| The achievements' badges (RetroAchievements) | `<cache>/badges/`, fetched again when emptied |
| The disc image's extracted tree | `<data>/discs/<image name>/` |
| The content root | `<data>/scripts/<image name>/`, with `language-<letter>/` inside for each language |
| Asset packs | `<data>/packs/<boot file>.bustpak`, or `$BUST_PACKS_DIR` |
| The remembered disc | `<data>/last_disc` |
| Mods delivered as `.zip` | unpacked under `<data>/mods/<name>/` |
| The run's log | `<state>/last_run.log`, written a line at a time beside stderr, at most 1 MB a run, in every build |

The content root follows the disc: a tree inside a directory named `disc` or `discs` has its content in the sibling `scripts/<tree name>/`, any other tree in `<tree>/../scripts/`, and a pack with no tree in `<data>/scripts/<the edition's boot file>/`. `$BUST_SCRIPTS` names the root outright. The engine's own scripts (menus, layouts, translations, stage and effect scripts) are `scripts/` beside the program's build directory, or the directory `$BUST_ENGINE_SCRIPTS` names.

The configuration, data and state directories by platform:

| Platform | Configuration | Data | State |
|---|---|---|---|
| Linux | `~/.config/bust_a_groove/` | `~/.local/share/bust_a_groove/` | `~/.local/state/bust_a_groove/` |
| Linux Flatpak | `~/.var/app/io.github.Keyaku.OpenGroove/config/bust_a_groove/` | `~/.var/app/io.github.Keyaku.OpenGroove/data/bust_a_groove/` | `~/.var/app/io.github.Keyaku.OpenGroove/.local/state/bust_a_groove/` |
| Windows | `%APPDATA%\bust_a_groove\` | `%USERPROFILE%\.local\share\bust_a_groove\` | `%USERPROFILE%\.local\state\bust_a_groove\` |
| macOS | `~/.config/bust_a_groove/` | `~/.local/share/bust_a_groove/` | `~/.local/state/bust_a_groove/` |
| Android | `files/config/bust_a_groove/` in the app's internal storage | `files/data/bust_a_groove/` | `files/.local/state/bust_a_groove/` |
| iOS | `Library/Application Support/config/bust_a_groove/` | `Library/Application Support/data/bust_a_groove/` | `Library/Application Support/state/bust_a_groove/` |

Android and iOS set the paths, the game data and the content root themselves; [platforms.md](platforms.md) lists them. `--settings FILE` moves the settings and the save slots to FILE's directory, and a file named `slotN` also selects slot N.

## The command line

A bare path is the disc. An option the program does not know, including `--help`, prints the usage and exits with status 1. `--version` prints the version and exits.

### The disc and the data

| Option | Meaning |
|---|---|
| `--disc PATH` | The disc: an image, a tree or a bare path. `$BUST_DISC` is the default. |
| `--pack FILE` | An asset pack for the game's data. `$BUST_PACK` is the default. With `--disc` too, a file is read from the tree first and from the pack when the tree lacks it. |
| `--choose-disc` | Opens the disc window first. |
| `--check-data` | Checks the game data (a pack of another version or layout, content that is not whole), prints each `DATA PROBLEM:` line, opens no window and exits 1 when there is a problem. |
| `--settings FILE` | Reads `settings.txt` and the save slots from FILE's directory. |
| `--pick-slot` | Shows the save-slot screen at the start. Without it the latest save loads. |

### Starting in a round

| Option | Meaning |
|---|---|
| `--battle` | Skips the title and the selects and starts a round. |
| `--stage CODE` | The first round's stage and its opponent. The default is `FRIE`. A run's number also works. |
| `--p1 CODE` | The player's dancer. The default is `FRIE`. |
| `--p2 CODE` | With `--battle`: the opponent, for a single round. The default is the stage's dancer. |
| `--single` | With `--battle`: one round with no run after it, as Free Play ends. |
| `--variant A\|B` | Forces the costume of both dancers. By default the ladder picks. |
| `--difficulty N` | 0 easy, 1 normal (the default), 2 hard. |
| `--announcer on\|off` | With `--battle`: the announcer, over the setting. |
| `--lang N` | The language for this run: 0 English, 1 French, 2 German, 3 Italian, 4 Spanish, 5 Japanese (the port's own text). The default is the settings'. |
| `--credits` | Opens the credits. |
| `--dview ID` | Opens the Dance View on dancer ID. |
| `--ending ID` | Plays dancer ID's ending movie and exits. It needs `--disc`. |
| `--fmv NAME` | Plays the movie `STR/NAME.STR`. |
| `--music N` | Plays song N (0 to 39, or 0 to 31 on the Japanese disc); -1 plays none. |

### Frames, captures and automation

| Option | Meaning |
|---|---|
| `--frames N` | Exits after N frames. 0 runs until quit. A `--headless` run with no `--frames` runs one frame. |
| `--headless` | Renders without a window. |
| `--shot FILE.png` | Writes a screenshot of frame 0. |
| `--shot-frame N` | Takes the `--shot` on game frame N. The run advances one game frame per loop and exits after the shot. |
| `--speed N\|max` | The game's speed from the start: N game frames for each frame of wall-clock time (1 to 16), or `max` for one per loop. |
| `--autoplay [low\|good\|best]` | Player 1 plays itself from the first round (the default is `best`). It needs the debug tools. `$BUST_AUTOPLAY` is the same. |
| `--auto FILE` | Runs an automation script (Lua) and exits 1 when an `expect` fails. `$BUST_AUTO` is the same. |
| `--debug on\|off` | The debug tools for this run: the freeze, the console, autoplay, the free camera. They are on by default; a release build has none. |
| `--error-line on\|off` | The error line for this run, with the same default. |
| `--console` | Opens the debug console's control socket. |
| `--cue-debug` | Logs every sound cue to stderr. |
| `--tr-dump FILE` | At exit, writes the port's strings that had no translation. |
| `--touch-sim` | Plays a touch device on the desktop: the left mouse button is a finger. |
| `--fx KIND` | Starts spark burst KIND (6 to 8) on player 0. A debug option. |
| `--selftest` | Checks the debug controls and exits. It needs no disc. |

Automation scripts, captures and the debug console are in [testing.md](testing.md) and [TESTING.md](../../.claude/docs/engine/TESTING.md).

### Graphics for one run

These override the settings for the run. `--preset` and `--difficulty` are saved; `--projection` is not, and neither are `--camera` and `--cam`.

| Option | Meaning |
|---|---|
| `--preset P` | The graphics type: `original`, `ps1-custom`, `performance`, `enhanced` or `custom` ("The graphics types"). |
| `--gl` | Draws with the OpenGL back end. |
| `--projection P` | `original`, `enhanced` (the float projection) or `perspective`. |
| `--camera C` | `original` (the stage's director, the default) or `lookat` (a plain look-at camera). |
| `--cam EX,EY,EZ,TX,TY,TZ` | Pins the camera at an eye and a target; the stage's path does not move it. |
| `--depth D` | `sort` (the original's painter's order), `refined` (the sort with a depth test among the scene's mesh faces; among each dancer's own faces alone under the original's projection or the software renderer) or `buffer` (a depth buffer for the whole scene, a debug choice). |
| `--lighting L` | `original`, `soft` or `off`. |

### Audio and movie export

These read the disc and write files; nothing else is loaded.

| Option | Meaning |
|---|---|
| `--music N --music-wav FILE` | Writes song N to a stereo WAV at 37.8 kHz. |
| `--xa-export DIR` | Writes every XA track (the 40 songs and the extras) to `DIR/music/` as WAV. It needs the raw XA files. |
| `--fmv NAME --audio-wav FILE` | Writes the movie's soundtrack to a WAV. |
| `--fmv NAME --headless --frames N --shot FILE.png` | Dumps the movie's frame N as a PNG. |

### Mods and models

These run with no disc and no window. A path names a mod directory or a `.zip`.

| Option | Meaning |
|---|---|
| `--check-mod PATH` | Lists what the mod brings and what it lacks. Exits 1 on an error. |
| `--pack-mod DIR [ZIP]` | Checks the mod and writes it as `DIR.zip` (or ZIP). A mod with errors is not packed. |
| `--install-mod PATH` | Copies a mod (a `.zip`, or a directory packed first) into the mods directory. |
| `--check-model FILE.glb` | Shows a dancer's model as the engine reads it: its rig and what each of the 84 clip slots plays. |
| `--dump-api` | Prints the scripts' API, one line per function. |

Writing mods is [modding.md](modding.md); the checks are described in [CONTENT.md](../../.claude/docs/engine/CONTENT.md).

### Examples

```sh
# a single round on FRIE's stage, in the enhanced look
bust_a_groove --disc "Bust a Groove.cue" --battle --single --stage FRIE --p1 HEAT --preset enhanced

# a headless capture of game frame 690
SDL_AUDIODRIVER=dummy bust_a_groove --headless --battle --shot out.png --shot-frame 690

# check a mod, then pack it
bust_a_groove --check-mod mods/example
bust_a_groove --pack-mod mods/example
```

## The settings

The settings are in OPTIONS on the main menu: SOUND, GAME, SAVES, CONTROLS and SYSTEM. SOUND and GAME are the original's pages; SYSTEM and CONTROLS are the port's. The picture's rows, the controls and the interface settings are stored in `settings.txt` as `key value` lines. [SETTINGS.md](../../.claude/docs/engine/SETTINGS.md) describes every row.

A page with many rows is split in tabs: L1 and R1, or a click or a tap on a name, switch them. The display and graphics settings and the language wait for APPLY (Start); every other setting is in force as it changes. A locked row is dim, and the help box says why. RESET TO DEFAULTS puts a page's settings back, after a question. A change that could lose the picture (another renderer, entering or leaving full screen) asks KEEP THESE SETTINGS? and reverts after ten seconds with no answer.

### The graphics types

The GRAPHICS TYPE row sets a group of values at once. PS1 (ORIGINAL) is the console's own look.

| Value | PS1 (ORIGINAL) | PS1 (CUSTOM) | PERFORMANCE | ENHANCED |
|---|---|---|---|---|
| Renderer | OpenGL | OpenGL | OpenGL | The faster of OpenGL and Vulkan, measured on the machine |
| Render resolution | 1X (512 by 256) | 1X, 2X open | The window's size | The window's size |
| Aspect | 4:3 | 4:3 | 4:3 | Widescreen |
| Filter | nearest | nearest | nearest | nearest |
| Colour | 15-bit, dithered | 15-bit, dithered | 15-bit, dithered | 24-bit |
| Projection | the original's integer one | the original's | the original's | float |
| Texturing | affine | affine | affine | perspective-correct |
| Depth | sorted | sorted | sorted | refined |
| Lighting | original | original | original | soft |
| Depth fog | original | original | original | off |
| Motion | the console's tick rate | the console's tick rate | the chosen frame rate | the chosen frame rate |

CUSTOM keeps whatever the rows hold; changing a row under PERFORMANCE or ENHANCED moves the type to CUSTOM, and PS1 (CUSTOM) keeps its own values apart. The two CUSTOM types are offered only where a row they would change is listed; a phone sets those rows itself, so it offers neither. Under PS1 (ORIGINAL) the GRAPHICS rows are locked. A renderer that does not start falls back to the software rasteriser, which draws the console's look pixel for pixel. [SHADERS.md](../../.claude/docs/engine/SHADERS.md), [VULKAN.md](../../.claude/docs/engine/VULKAN.md) and [rendering.md](rendering.md) cover the renderers.

### The graphics rows

The tabs are DISPLAY, GRAPHICS, INTERFACE (with BACKGROUND and STARTUP) and GAME DATA (the language, the disc and a phone's own rows).

| Group | Rows |
|---|---|
| DISPLAY | GRAPHICS TYPE; WINDOW TYPE (windowed, borderless, full screen); WINDOW RESOLUTION; DISPLAY ASPECT (4:3, 16:9, 16:10, 21:9, 32:9); FIT MODE (fit or stretch); FRAME RATE (30, the display's rates, and unlimited); VSYNC |
| GRAPHICS | RENDER RESOLUTION (match the window, or 1X to 8X the console's picture); RENDER ASPECT; RENDERER (software, OpenGL, Vulkan); DITHERING; TEXTURE UPSCALING (off, AUTO by the picture's size, or 2X, 3X or 4X the stage's and dancers' textures; ENHANCED sets AUTO); FONT SMOOTHING (off by default, ON, or AUTO: with texture upscaling, except in battles on a weak GPU); UPSCALE FILTER; VERTEX PRECISION (the console's wobble or precise); TEXTURE CORRECTION; DEPTH (sorted or refined); COLOUR DEPTH (24-bit, the console's 15-bit, or under Vulkan a 16-bit frame, lighter on a weak GPU); LIGHTING (original, soft, off); DEPTH FOG |
| INTERFACE | SHOW HUD; SHOW SCORE; SHOW FPS |
| BACKGROUND | ACTIVE IN BACKGROUND; MUTE IN BACKGROUND |
| STARTUP | LOGOS; INTRO MOVIE |

A phone or a tablet lists a shorter set (the type sets the rest) and always fits the picture to the screen. The renderer choices on each platform are in [platforms.md](platforms.md). A machine whose hardware draws one picture only (the PSP) has one graphics set: the engine holds the PS1 type's values and 15-bit colour there whatever the settings file says, and lists RENDER ASPECT, DITHERING and FRAME RATE alone of these rows. The engine asks that system for the processor clock each frame rate needs ([PSP](psp.md#clock-frequencies)).

### Sound

OPTIONS > SOUND is the original's page, drawn on the disc's own plates:

| Row | Values |
|---|---|
| Music volume | a slider |
| Effects volume | a slider |
| Song | vocal or instrumental |
| Output | stereo or mono |
| Test music, SE test | play a track or a sound effect from the disc |
| Reset sound | restores the original's values |

The page has the original's look (a menu file's `look`, [MENUS.md](../../.claude/docs/engine/MENUS.md) "Looks"). On a disc whose option screen the engine does not extract, it has no test rows. The background rows above mute the game while its window is out of focus.

### Language

The LANGUAGE row in SYSTEM's GAME DATA tab picks English, French, German, Italian or Spanish, and a sixth choice, the port's own text in Japanese. A change applies on APPLY, in place: the content, the translations, the menus' art and the announcer are loaded again. The five European languages are the disc's own; the NTSC-U disc carries them all, though its own menu offers two, and the Japanese disc has one. `--lang N` picks the language for one run. [LANGUAGES.md](../../.claude/docs/engine/LANGUAGES.md) describes the sources of each language's words.

### Game data

Confirm on the GAME DATA row of SYSTEM's GAME DATA tab opens the page of the packs the engine found, the folder of packs and the import. It looks in the packs folder ([Where the files are](#where-the-files-are); `BUST_PACKS_DIR` moves it) and in the folders of `BUST_PACKS_EXTRA`; Android and iOS add their own ([platforms.md](platforms.md)). It also looks in one folder of your choice. Only regular files named `*.bustpak`, `*.obb` or `game.pack` that hold a valid pack are listed. The scan follows no link, reads no more than the pack's header, contents list and version, and runs nothing from a pack.

The page has three parts:

- IMPORTED PACKS lists the packs in the app's own folders: what an import wrote and what was put there.
- PACKS FOLDER holds the FOLDER row. Its value is NOT SET until a folder is chosen: Confirm opens the system's folder dialog. A folder with no pack in it is refused with a notice and is not kept. A kept folder lists its packs under ORIGINAL (no mod inside) and MODS, and they are played from where they are. FORGET THE FOLDER stops looking there and touches none of its files.
- IMPORT GAME DATA opens the disc window on a desktop (a `.cue`, a `.bin`, an `.iso`, a folder of the disc's files or a pack) and the system's document picker on Android.

Two files of the same content are listed once: a pack that was imported and is also in the chosen folder shows under IMPORTED PACKS only.

Each pack's row shows:

| Part | Meaning |
|---|---|
| Edition and version | The disc edition (PAL, NTSC-U, JA) and the version of the content inside (`V97`). A gold star marks a pack of the running engine's version. A pack of another version still plays: its content is made again at the start. |
| Origin | ORIGINAL: a pack this engine makes from an unmodified disc. UNKNOWN: any other pack without a mod in it (made by another version, from a different dump, or changed by hand). MODDED: a disc's pack with a mod inside. MOD: a mod alone, which is not a disc and cannot be played by itself. |
| Mark | The list's mark on the pack being played. |

The help line names the file and its size, and says whether a mod in it changes the game. A mod of textures and translated text alone does not, and leaves [RetroAchievements](retroachievements.md) earnable; any other mod blocks them. The engine recognises and labels a mod inside a pack and does not load it yet.

Confirm on another pack asks PLAY THIS DISC?; YES remembers it and starts the game again on it.

### The game rows

On Android, OPTIONS > SOUND also has SOUND DELAY for a Bluetooth output with a CALIBRATE screen that sets it by ear. The delay applies only while the sound goes to a Bluetooth output: the battle follows the music as heard, the dancers' own sounds are sent early, and the movies' pictures wait for their sound. A sound that answers a press (a menu's, a miss) cannot be sent early. OPTIONS > GAME holds DIFFICULTY, PROMPTS, ENTERED STEPS (the steps of a prompt row already entered drawn dimmed, off by default; a step is marked only once the coming confirm will count it, and the confirm's own button never is), ATTACK BUTTON (the attack's button beside the stock icons, dimmed while no attack can be made, off by default), ANNOUNCE BATTLERS, FEVER TIME, ON LOSS (a RETRY / QUIT prompt after a lost Story round, or the original's CONTINUE? countdown with its buttons named), DANCER WANDERING, PRESS TIMING, INTRO POSES, and the save slot's STAGE ORDER and CPU CURVE. The versus select also offers the stage the original's never does, once its dancer is unlocked. On the stage with a giant, the giant is the computer's dancer as in the original; in the Tutorial it is the player's, in versus the dancer of whoever picked first, else the other's, and without that dancer both stand on the buildings. EXTRA > CHEATS has a GIANT goof that gives the place to the first picker's dancer (the player's against the computer) whoever it is. CONTROLS holds the keyboard and pad bindings, the button icon set and the touch layout ([CONTROLLERS.md](../../.claude/docs/engine/CONTROLLERS.md)). SAVES manages the six save slots, which load the latest save at the start and save as the game goes.

## Asset packs

An asset pack is one file made from the player's disc. It holds the textures as the disc's own TIM images and the sound clips as the disc's own ADPCM blocks, both deflated like the other data, the movies and songs as the disc's sectors in a packed form that gives every byte back (the songs' sound and the movies' frames through coders of the engine's own, `src/pack/xacodec.c` and `src/pack/mdcodec.c`), both in chunks that are read and unpacked as they play, and the content scripts, so a pack alone starts the game. A game run from a pack draws the same frames as one run from the disc. A pack holds game data: it is a build product and is never distributed.

`bustpack` makes and inspects packs. `make` builds it beside the game (`build/bustpack`; `make pack` builds it alone).

```sh
bustpack pack    --disc "Bust a Groove.cue" --out game.bustpak [--music flac] [--quick]
bustpack extract "Bust a Groove.cue" --out disc-tree
bustpack list    game.bustpak
bustpack unpack  game.bustpak --out dir
bustpack verify  game.bustpak --disc "Bust a Groove.cue"
bustpack obb     --disc "Bust a Groove.cue" --out obb/ [--version-code N]
bustpack icons   [--disc DIR | game.bustpak] --out icons/
bustpack bundle  --release <download> (--disc "Bust a Groove.cue" | --pack FILE) --out <package>
```

| Command | What it does |
|---|---|
| `pack` | Writes the pack from a disc tree or an image. `--music flac` also stores the songs as FLAC, about 2.8 times larger. |
| `extract` | Writes a disc tree from an image, with the raw sectors the music and movies need. |
| `list` | Lists the entries of a pack. |
| `unpack` | Writes a pack's entries as files: the textures converted to PNG, the movies as their raw sectors, the rest as text and raw files. |
| `verify` | Re-derives every asset from the disc and compares it with the pack bit for bit. |
| `obb` | Writes the pack under the name Android gives an expansion file, `main.<version code>.io.opengroove.engine.obb`. |
| `bundle` | Makes a ready-to-play package for one system from its release download and the disc ([installing.md](installing.md#ready-to-play-packages)). |
| `icons` | Writes the application icons from the disc. They are game content: keep them out of the repository. |

A pack is selected with `--pack FILE` or `$BUST_PACK`, or recorded in `last_disc` by the disc window. A pack made by another version of the engine runs but reports `DATA PROBLEM:` lines in the log and a message on the screen; `--check-data` lists them. The pack's layout and the verification are in [DISTRIBUTION.md](../../.claude/docs/engine/DISTRIBUTION.md).

## Environment variables

`BUST_*` variables set where the files are, force a back end for a run or switch diagnostics on. The command-line options above cover the rest, so the variables are mostly for the places that have no command line (Android, iOS, a launcher, a script).

| Variable | Effect |
|---|---|
| `BUST_DISC`, `BUST_PACK` | The disc and the pack, as `--disc` and `--pack`. |
| `BUST_PACKS_DIR` | The directory of imported packs, over `<data>/packs/`. |
| `BUST_PACKS_EXTRA` | More folders to look for packs in, absolute paths with `:` between them (`;` on Windows). |
| `BUST_SCRIPTS` | The content root. |
| `BUST_ENGINE_SCRIPTS` | The engine's own scripts directory. |
| `BUST_MODS` | The mods directory, over `<config>/mods/`. |
| `BUST_NO_PICKER` | Never opens the disc window. |
| `BUST_IMPORT_FAIL` | A text key (`import.not_a_disc`): opens the failed import's TRY AGAIN? prompt with that reason at the first front-end frame, on any platform (a test's). |
| `BUST_RENDERER` | `gl`, `software` or `vulkan` for this run, over the saved setting. |
| `BUST_VK_DEVICE` | The index of the Vulkan device to draw on. Without it: a discrete GPU first, then an integrated one. |
| `BUST_GL_GPU` | `0`: the OpenGL renderer keeps the system's default GPU. Without it, on a Linux machine with more than one GPU, the engine asks the driver for the discrete one (Mesa's `DRI_PRIME`, NVIDIA's render offload); a `DRI_PRIME` you set yourself is kept. |
| `BUST_RENDERER_BENCH` | `1` measures the renderers at the start, `0` never does. |
| `BUST_BATTLE` | `1` starts in a round, as `--battle`. |
| `BUST_AUTO`, `BUST_AUTOPLAY` | An automation script; an autoplay level. |
| `BUST_CONSOLE` | `1` opens the control socket; a port number from 1024 listens on that TCP port on `127.0.0.1`. |
| `BUST_STRICT_DATA` | `1` stops a run whose game data is not as expected (exit status 3). |
| `BUST_TOUCH_SIM` | `1` plays a touch device on the desktop, as `--touch-sim`. |
| `BUST_TRACE`, `BUST_TIMING_LOG`, `BUST_TEXT_LOG`, `BUST_SCRIPT_PROF` | Per-iteration trace to a file, frame timing, text-fit and script profiles. |
| `BUST_SLOW_IO` | `<MB/s>[,<ms>]` makes every file read take a slower drive's time. |
| `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_STATE_HOME` | The three directories above. |
| `SDL_VIDEODRIVER`, `SDL_AUDIODRIVER` | SDL's own. `dummy` for both suits runs with no screen or sound card; `offscreen` suits video alone. |

The diagnostics are described in [TESTING.md](../../.claude/docs/engine/TESTING.md).
