# Platforms

The engine runs on the desktop (Linux, Windows, macOS), on Android and on iOS from one C11 code base. SDL3 provides the window, audio, input and clock on every platform; the platform layer is `engine/src/platform/`. This page describes each platform, the controllers and touch controls, and what differs between them. Building is in [building.md](building.md), running in [running.md](running.md) and rendering in [rendering.md](rendering.md). The research record is [ANDROID.md](../../.claude/docs/engine/ANDROID.md), [IOS.md](../../.claude/docs/engine/IOS.md), [CONTROLLERS.md](../../.claude/docs/engine/CONTROLLERS.md), [DISTRIBUTION.md](../../.claude/docs/engine/DISTRIBUTION.md) and [PORTABILITY.md](../../.claude/docs/engine/PORTABILITY.md).

## What every platform shares

- **The game data is the player's own.** No release archive contains any. The engine reads a disc tree, a disc image (`.cue` with its `.bin`, a raw `.bin`, a cooked `.iso`) or an asset pack (`.bustpak`) made from the disc by `bustpack`. A raw `.bin` gives the whole game; a cooked `.iso` lacks the music and the movies' audio.
- **The same editions.** The PAL, NTSC-U and Japanese discs run on every platform, in the five European languages of the PAL disc plus the port's text in Japanese.
- **Settings and saves** live in the configuration directory, the profile and extracted content in the data directory, logs in the state directory. The save slots and settings file are the same format everywhere.
- **Mods** install the same way: a `.zip` or folder in the mods directory ([modding.md](modding.md)).
- **No game data present** is not an error: the engine starts the content-less front end and says NO CHARACTERS LOADED, or opens the disc window or picker.

## The desktop

### Linux

- A Linux archive (`OpenGroove-<tag>-linux-x86_64.tar.gz`) carries SDL3 beside the binary and finds its scripts at `../scripts` and its fonts at `fonts/` from the binary's own directory. A Flatpak bundle (`OpenGroove-<tag>-linux-x86_64.flatpak`) installs with `flatpak install --user <file>`; its sandbox reads the home directory and removable media (a `.cue` names a `.bin` beside it) and sees every device for the controllers, and its settings go to `~/.var/app/<id>/`.
- Paths: configuration `$XDG_CONFIG_HOME/bust_a_groove/`, data `$XDG_DATA_HOME/bust_a_groove/`, state `$XDG_STATE_HOME/bust_a_groove/`, defaulting to `~/.config`, `~/.local/share` and `~/.local/state`.
- Under Wayland SDL picks Wayland first. When Steam's overlay is preloaded (`LD_PRELOAD` names `gameoverlayrenderer`) the engine asks SDL for `x11,wayland` instead, since the overlay reads input through Xlib; `SDL_VIDEO_DRIVER` in the environment overrides it. The log names the driver in use (`video: x11`).
- Added as a non-Steam game, the Linux archive runs under Steam on the Steam Deck and desktop Linux; a Windows archive runs under Proton.

### Windows

- `OpenGroove-<tag>-windows-x86_64.zip` holds the program and `SDL3.dll`; the MinGW threads runtime is linked in, so nothing else is needed. The program carries an icon and version information.
- Paths: configuration and saves under `%APPDATA%\bust_a_groove\` (the XDG variables win when set), independent of the install directory.
- A POSIX-only part, the debug control socket, is left out of the Windows build.

### macOS

- `OpenGroove-<tag>-macos-<arch>.zip` holds `OpenGroove.app` for arm64 or x86-64. Scripts and fonts sit in `Contents/Resources`, SDL3's framework in `Contents/Frameworks`. The bundle is signed ad hoc and not notarised, so Gatekeeper asks on the first start.
- Paths follow the XDG defaults: `~/.config/bust_a_groove/` and the like.

### First start on the desktop

A start with no disc named and none remembered opens the disc window: drop the disc's `.cue` or `.bin` (or an `.iso`, or a pack) on it, press BROWSE for the system's file dialog, or pick a disc already imported. The import extracts the image, packs it to `<data dir>/packs/<boot file>.bustpak` with a progress bar, and the program starts again on the new pack. The chosen pack is remembered in `<data dir>/last_disc`, so later starts need no window. `--choose-disc` (and GAME DATA's IMPORT GAME DATA) opens the window first. A disc or pack named on the command line, `--headless`, an automation script or `--shot` skip it.

### Window and display

The desktop lists every window row in SYSTEM: window size, fullscreen and its display modes, the fit (FIT or STRETCH), vsync, the render resolution and aspect, and the frame rate. FRAME RATE offers 30, the display's own rates and the caps below the top rate, then UNLIMITED. The game's clock stays the console's vblank whatever the draw rate.

## Android

The engine is an APK of the same C sources, with SDL3 providing the activity, window, audio and controllers. The package is `io.opengroove.engine` and the label OpenGroove. The device needs Android 5.0 or later and OpenGL ES 3.0 hardware. The default ABI is `arm64-v8a`; the release APK carries four (`arm64-v8a`, `armeabi-v7a`, `x86`, `x86_64`).

### The build

There is no Gradle. `engine/ports/android/build.sh` drives the NDK, `javac`, R8, `aapt2`, `zipalign` and `apksigner` directly.

- **Requirements:** the Android SDK (`$ANDROID_HOME`) with a platform, build-tools 35 or later, the SDK's CMake and an NDK (`$NDK` or the newest installed); a JDK; `curl` and `zip`. SDL3's source tree and Jetpack WindowManager with its runtime dependencies are fetched once, each checked against a SHA-256 in the script.
- **Debug build:** `ports/android/build.sh` writes `build/android/bust_a_groove.apk`, signed with the debug key.
- **Release build:** `RELEASE=1 KEYSTORE=<key store> ports/android/build.sh` signs with your own key (its password from `KEYSTORE_PASS` or the file `KEYSTORE_PASS_FILE`, never an argument), leaves the debug tools, the log files and the debuggable flag out and writes `bust_a_groove-release.apk`. `VERSION_CODE` and `VERSION_NAME` set the package's version (the name defaults to the engine's own: the `VERSION` file, else `git describe`); an update installs only over a lower version code signed by the same key. The repository holds no key.
- `ABIS="arm64-v8a armeabi-v7a x86 x86_64"` builds several ABIs.
- The device scripts (`install.sh`, `push-obb.sh`, `run.sh`, `deploy.sh`) refuse to run unless `ANDROID_SERIAL` names an attached device, so several connected devices cannot be confused.

### The packs and where they go

The APK holds no game data. The game data is a pack, a `.bustpak` file; an Android expansion file (`main.<versionCode>.<package>.obb`) is the same file under another name. The app looks for packs in three places and lists what it finds in OPTIONS > SYSTEM > GAME DATA > GAME DATA ([running.md](running.md#game-data)):

- its own packs folder, `/sdcard/Android/data/io.opengroove.engine/files/packs/`, where an import writes;
- its OBB folder, `/sdcard/Android/obb/io.opengroove.engine/`, which an app reads without a storage permission;
- a folder of your choice, picked with the system's folder picker (the FOLDER row of that page). The app is given read access to that one folder and asks for no storage permission. A folder with no pack in it is not kept, and a pack there that is a copy of an imported one is listed once.

It plays the pack chosen in that page, else the first it finds of its own version.

Two ways to make it:

- **On a computer:** `make` builds `bustpack` with the game, then `build/bustpack obb --disc "<dump>.cue" --out obb/` writes the file (about 200 MB). `ports/android/push-obb.sh` copies it to the device, or any file manager or USB copy does.
- **On the device:** OPTIONS > SYSTEM > GAME DATA > IMPORT GAME DATA opens the system's document picker. It takes a raw `.bin`, a cooked `.iso` or a pack built on a computer (told by its magic bytes). A `.cue` picked alone is refused with PICK THE .BIN; picked together with its `.bin` (a long press selects several), the `.bin` is imported. A folder of the disc's files is taken by the desktop's disc window only. The import writes the pack into the packs folder as a `.part` file and renames it when whole, shows the step on screen (CHECKING THE FILE, READING THE DISC, PACKING, COPYING), then restarts the app on the new data. A failure leaves the old data unchanged and asks TRY AGAIN?, with the reason and the row to import from later: YES opens the picker again, NO goes on to the main menu. The free space is checked first. Packing a disc image holds about 220 MB of RAM at its peak (the packer's batches; it is freed when the app restarts), so on a device with less than 512 MB make the pack on a computer (the first way above) and import that.

An app started with no game data runs the content-less engine, says NO GAME DATA and opens the picker; a ready-to-play package ([installing.md](installing.md#ready-to-play-packages)) copies its own pack instead. The app has the system make its OBB directory at its start. When copying an OBB with `push-obb.sh`, push it before installing the APK: a directory made by the shell first is not the app's, and the app cannot open it.

### Controls

- **Touch** is SDL's touch-to-left-button-mouse: a press points, a release without a drag is the click, a drag scrolls a list. On the dancer selects a press does not point: the release without a drag picks the dancer. On the 1P select only a drag on the list scrolls it; a swipe left or right on a side changes that side's dancer (the opponent's while Free Play picks it), left going down the list and right up it (mirrored on the opponent's side), and the portraits slide with the finger. On top of it the engine draws touch buttons (the d-pad, the four face buttons, START or PAUSE) that press the same pad bits the screens already read. See "Touch controls" below.
- **The back button or gesture** reaches the engine as a key: on a menu it is BACK, at the title and the top menu it sends the app behind the others, in a round it does nothing.
- **The volume keys** change the media stream's volume, and the engine draws its own small volume bar at the top centre instead of the system's slider.
- **Controllers** work as on the desktop ("Controllers").
- **A mod** opened with the app or shared to it (`application/zip`) is installed as a mod, with the notice MOD INSTALLED.

### Folds, screens and display out

- **Folds and two screens.** A fold's hinge, or the gap between two screens, is a rectangle in window pixels. When it cuts the output across (as wide as the output), the picture fits the part above it and the touch controller takes the part below. When it cuts along (as tall as the output), the picture fits the part beside it, centred, and the controller keeps its layout over the whole screen. The hinge comes from Jetpack WindowManager, and only a fold held half open or a hinge between two screens separates. `BUST_HINGE` simulates one: `x,y,w,h` in pixels, or `across F[,T]` or `along F[,T]`, a separator at fraction F of the height or width, T pixels thick.
- **Orientation.** SYSTEM > ANDROID SETTINGS > ORIENTATION is LANDSCAPE (the default) or PORTRAIT. Upright, the picture is 4:3 across the width at the top and the space below it is the controller's own.
- **Display out.** An external display shows the system's mirror of the phone by default (MIRROR). EXTEND shows the game on the external display and leaves the phone's screen to the touch controller, sized toward a game pad's, with START in PAUSE's place. EXTEND needs OpenGL.
- **Desktop-like windows** (free-form or split windows, PC-class devices, ChromeOS) are detected, and the phone-only rules of the settings do not apply there.

### Runtime paths and debugging

| What | Where |
|---|---|
| Settings and save slots | `/data/data/io.opengroove.engine/files/` (`config/`, `data/`) |
| The packs | `Android/data/<package>/files/packs/`, `Android/obb/<package>/`, and the folder chosen in GAME DATA |
| The content scripts | `files/scripts`, unpacked from the pack |
| The engine's own scripts | packed as APK assets and copied to `files/engine-scripts`; a start writes only the files whose bytes changed |
| The log | `/sdcard/Android/data/io.opengroove.engine/files/log.txt` and logcat, tag `bust`; a development build's `log.txt` holds all of stderr (`stdout.txt` beside it) |

The app takes no command line from a shortcut. `ports/android/run.sh --battle --gl` restarts it with arguments, and `env.txt` in the app's files directory (`KEY=VALUE` lines, loaded into the environment before the engine starts) sets `BUST_TIMING_LOG`, `BUST_TRACE`, `BUST_AUTO`, `BUST_TOUCH_LOG`, `BUST_STRICT_DATA` and the like. `ports/android/set-env.sh KEY=VALUE ...` writes it owned by the app.

Some devices refuse `run-as` or list the OBB directory with an error; the engine then asks that folder for the OBB's names, and the OBB route works either way.

### Lifecycle

SDL freezes the engine while the activity is paused. The engine's own background freeze holds the loop when the app loses focus without pausing (the recent apps list, the notification shade). Coming back from Home or another app opens the pause in a round, and the frame clock starts over with no catch-up frames.

## iOS

The engine is an `.ipa` built on Linux with no Mac and no Xcode: LLVM's `clang` and `ld64.lld`, CMake and Ninja, an iPhoneOS SDK and SDL3 as a static library. The package is `io.opengroove.engine`. The device needs iOS 11.0 or later, arm64 and OpenGL ES 3.0.

### The build and signing

```sh
ports/ios/build.sh                                                  # build/ios/OpenGroove.ipa
build/bustpack pack --disc "<dump>.cue" --out game.bustpak    # the game data, from the player's own disc
```

- `ports/ios/build.sh` fetches SDL3 and, unless `IOS_SDK=<dir>.sdk` points at one, a redistribution of an iPhoneOS SDK's headers and stubs; the bundle is assembled by hand and zipped.
- The `.ipa` is signed ad hoc, which is not a store signature. A sideloading tool signs it again with the owner's own identity on install. Under a free developer identity the app expires after seven days and is installed again.
- The Vulkan renderer through MoltenVK is built in (`VULKAN=0` leaves it out); its framework is fetched once, checked against a SHA-256, and goes into the bundle with its licence. MoltenVK needs iOS 15.

### Game data and paths

- Copy `game.bustpak` into the app's folder in the Files app (Documents), or into its `packs` folder there. The engine lists every `*.bustpak`, `*.obb` and `game.pack` of the two in OPTIONS > SYSTEM > GAME DATA > GAME DATA and plays the one chosen, else the first of its own version; choosing another closes the game, which plays it when opened again. An unpacked tree in `Documents/disc/` also works.
- Settings and saves are in `Library/Application Support/{config,data,state}`, not shown in Files. `Documents/log.txt` is visible in Files: a release's holds the engine's messages, a development build's all of stderr, with `stdout.txt` beside it.
- The app takes no command line. `Documents/env.txt` holds `KEY=VALUE` lines that override the environment, as on Android. `BUST_CONSOLE=7777` there opens the debug console as a loopback TCP listener, which makes it the way to drive the app from the device itself.

### Differences

- Every window is fullscreen and uses the screen's own pixel density; the window settings do not apply.
- The engine runs on the main thread, within iOS's stack limits.
- The app holds in the background: iOS ends an app that issues GL commands there, so the event pump pauses the audio and waits, then resets the frame clock on the return.
- The audio category is `playback`, so the music plays with the silent switch on.
- No RetroAchievements: the engine has no HTTPS client for Apple's systems yet, so EXTRA has no row for it ([RetroAchievements](retroachievements.md)).

## PSP

A build for the PSP exists as work in progress. Its code is a folder of its own, `ports/psp/src/`: the start-up, the graphics chip's driver and a header of the PSP's answers to the questions the general code asks about a machine (`src/util/machine.h`); `src/` names no PSP and no other build compiles that folder. `ports/psp/build.sh` fetches the pspdev toolchain and makes the program's folder (`EBOOT.PBP`, the engine's scripts and fonts, a `packs/` folder for the game's pack), and `ports/psp/run.sh` runs it in PPSSPP's headless runner. It starts, finds its pack and plays a round. The PSP's graphics chip, which has no shaders, draws the frames: the fixed-function pipeline (`rendering.md`) hands it the sorted polygons through a driver of its own (`ports/psp/src/gu.c`), with palette textures, the console's blends, the mask bit, the console's 15-bit colour and, when the player turns it on, its dithering as the chip's own states. A PSP plays with one graphics set: the PS1 type's picture in 15-bit colour, drawn for its 480 x 272 screen. Its settings screen lists RENDER ASPECT, DITHERING and FRAME RATE alone of the picture's rows, and no window or keyboard rows. FRAME RATE is 60 or 30 and applies to the rounds as well: 60 draws a round at every refresh, 30 draws the console's 30 pictures a second. The processor's clock is not a setting: the engine asks the system for the lowest clock that holds what it shows, so that the battery lasts, and goes by the clock the system then reports. That is 222 MHz, the clock a PSP starts a program at, for 60 pictures a second, 133 MHz for FRAME RATE 30 and 190 MHz while a movie plays; it never asks for more than 222. Where the system holds a lower clock than the full rate needs (a custom firmware's setting) a round is drawn at 30 whatever FRAME RATE says, and the menus stay at FRAME RATE. Its EXTRA menu has no NETWORK, SHADERS or RETROACHIEVEMENTS row, and GAME DATA lists the packs in the program's folder without a folder to choose or an import. Its pack is one made with `bustpack pack --quick`: the smaller pack's song coder is too heavy for that processor. The PSP's processor has no double-precision arithmetic, which Lua's numbers and parts of the engine use: the build carries its own routines for it (`platform/softdouble.c`, IEEE results to the bit) in place of the compiler library's far slower ones. In the emulator a round keeps its song's pace and shows 60 pictures a second on every stage at 333 and 300 MHz, or the console's 30 at FRAME RATE 30 and under 300 MHz. Netplay, RetroAchievements and the Vulkan and OpenGL renderers are not part of that build. The details and the measurements are in `.claude/docs/engine/PSP.md`.

The chip transforms the dancers' meshes, the stage's, the floor and the shadows itself (`gfx/mesh_chip.h`): their corners are written once in the chip's memory, a frame gives the nodes' matrices, and the chip projects them. It orders their faces with a depth buffer, and the light pass runs on the PSP's vector unit. A stage's faces that a depth buffer cannot order (semi-transparent ones, a decal on its wall) keep their sorted order, and the few faces a frame that the chip cannot draw the way the console did (too near the eye, or larger than the console drew) go through the software path. A round then keeps 60 pictures a second at the PSP's stock 222 MHz. What the chip transforms is drawn at fractional positions with perspective-correct textures, not on whole pixels as the console drew it. The measurements are in [PSP.md](../../.claude/docs/engine/PSP.md).

## Controllers

Every pad goes through SDL3's gamepad layer, which reads the buttons by position (south, east, west, north). On a Nintendo pad the south button is B. The engine adds nothing per pad beyond the icons it draws.

- **Support.** SDL3 covers the DualShock 3, 4 and DualSense, Xbox 360, One and Series pads, Switch Pro and Joy-Con, the Wii Remote with Classic Controller and Wii U Pro, and the Steam controllers. The engine turns on the Wii and Steam HIDAPI drivers at default priority, so the environment can switch them off. On Linux, HIDAPI needs read access to `/dev/hidraw*` (Valve's `steam-devices` udev rules grant it); without it the kernel drivers' evdev devices serve the pads with the same layout.
- **No device scans.** HIDAPI's libusb backend is off and hot-plugs come from udev, not polling, so a re-scan never stalls the main loop. The engine enumerates once at start and follows added and removed events.
- **Steam Input.** The engine needs no code of its own: a pad remapped in Steam Input works as remapped, and its icons are the real pad's.
- **Each player's pad.** The first pad connected is player 1's, the next player 2's. A pad stays its player's while connected, and the same pad coming back is that player's again. A round with one human reads player 1's pad alone.
- **Keyboard and mouse defaults.** In the menus: CONFIRM Enter or C, BACK Backspace, the arrows, PREVIOUS / NEXT MODE Q and E, HELP - COSTUME Tab. In a battle: PAUSE P, the steps on the arrows, DODGE Space or mouse button 4, MOVE 1 C or the left click, MOVE 2 X or the right click, ATTACK Z or mouse button 5, LEVEL SKIP 1. Esc opens the screen's prompt and cannot be rebound. Every action has two keys, rebindable in CONTROLS > KEYBOARD (Left / Right or the mouse pick the place, Esc cancels a capture, Delete empties a place); a key may hold one menu action and one battle action. The left and right clicks cannot hold a menu action. Controller Cross and Circle confirm and go back (swapped under the Japanese layout) and Start pauses.
- **Button icons.** CONTROLS > CONTROLLER ICONS is AUTO (the default), ORIGINAL, PLAYSTATION, XBOX, NINTENDO or STEAM. AUTO follows the device used last: a pad's press makes it the pad, a key's press the keyboard, a touch the touch screen. ICON LAYOUT chooses a brand's layout, and ICONS AS TEXT draws the buttons' names instead of pictures. The pictures are CC0 icons committed with the engine, and which layout a pad gets is data (`scripts/assets/icons/pads.bdat`), so a new controller is a rule in a mod's copy of that file.
- **Under touch**, AUTO resolves to the original console symbols and the menus show no button icons but the confirm button's.

## Touch controls

On a device with a touch screen, or on the desktop under `--touch-sim`, the menus and a battle are played by touch. SDL turns a touch into a left-button mouse press, so the menus' mouse path is the touch path. On top of it are the on-screen buttons.

- **TOUCH BUTTONS** (CONTROLS > TOUCHSCREEN) is AUTO, SHOW or HIDE. AUTO shows them from the start where touch is the main input (Android, iOS, `--touch-sim`) and, on a desktop, from the first touch; a pad or key input hides them and a touch shows them again. The touch that shows them presses nothing.
- **In a battle:** the d-pad at the bottom left (eight 45-degree sectors, a finger may slide across it), the four face buttons as a diamond at the bottom right (Triangle top, Square left, Circle right, Cross bottom), PAUSE at the top right. Several fingers hold several buttons. The buttons draw the face buttons of the icon set in force.
- **On Practice's level select:** the battle's buttons it uses, in their places: the d-pad's LEFT and RIGHT, the confirm face button and PAUSE, without the bar.
- **In a menu:** the bottom bar with CONFIRM on the left, BACK on the right and the help in the middle. On a phone or a tablet it is on every menu, a controller connected or not (HIDE leaves it out of the menus that have none on a desktop); the main menu and the 1P select end above it. The title has no buttons: a tap anywhere starts.
- **Taps.** A tap that goes down and up inside one frame is a click. A list value takes its next value on confirm, since there is no Left or Right. On the dancer selects a tap only moves the cursor and CONFIRM confirms.
- **The layout editor** (CONTROLS > TOUCHSCREEN > TOUCH LAYOUT) places the d-pad, the face-button block, START and, on the controller frame, SELECT. A finger drags an item, two fingers size a block, SNAP catches centres and edges, and no two items overlap. RESET, UNDO, SNAP and DONE sit at the top. The layout is kept per way the screen is held.
- **Safe areas.** The buttons keep off a display cutout and rounded corners, and on Android their rectangles are excluded from the system's edge swipes, so a slide across the d-pad is not taken for Back.
- **Where they draw.** Under OpenGL and Vulkan the buttons belong to the screen, not the picture: they are laid out over the output's whole height and draw in the margins of a pillarboxed picture, unaffected by the console's colour depth or filter. The software renderer has no screen layer, so there the buttons draw inside the picture, with the face discs elliptical to compensate for the non-square drawing unit.
- **Testing without a screen.** `--touch-sim` (or `BUST_TOUCH_SIM=1`) makes the desktop play a touch device: the left mouse button is a finger and Esc is the back button. `BUST_MOBILE_SIM=1` (Android layout) or `2` (iOS) makes a desktop build behave as a phone for the upright and fold layouts, and `BUST_TOUCH_EDIT=1` opens the layout editor at the start. The automation's `touch(x, y)` and `lift()` and `state().touch` drive and read them ([testing.md](testing.md)).

## What differs per platform

| | Desktop | Android | iOS |
|---|---|---|---|
| Renderers | software, OpenGL 3.3, Vulkan 1.3 (built in unless `make VULKAN=0`) | OpenGL ES 3.0 and Vulkan; starts on Vulkan, falls back to OpenGL; never software | OpenGL ES 3.0; Vulkan through MoltenVK is a choice; never software |
| Default renderer | Vulkan on a fresh start, OpenGL where Vulkan does not start; a graphics type then chooses its own (ENHANCED measures OpenGL against Vulkan) | Vulkan | OpenGL |
| Window | every window row listed | fullscreen; display modes read from the device | fullscreen, native pixel density |
| Vsync | a setting | always on | always on |
| Command line | full | an intent extra (`ports/android/run.sh`), `env.txt` | none; `env.txt` |
| Game data | `--disc`, a pack, the first-start window | packs in its folders, or the import | packs or a tree in Documents |
| Config path | `$XDG_CONFIG_HOME/bust_a_groove/`, Windows `%APPDATA%\bust_a_groove\` | `files/config/` in the app's storage | `Library/Application Support/config/` |
| Log | stderr and `<state dir>/last_run.log` | logcat and `log.txt` in the external files directory | the device's console and `Documents/log.txt` |
| Audio | SDL3's default device | the output's own rate and burst, low-latency mode, game usage | CoreAudio, `playback` category |
| Debug socket | Unix socket or TCP, POSIX builds | none | TCP via `env.txt` |
| Input | keyboard, mouse, pads | touch, pads, volume keys, back | touch, pads, pointer |
| Orientation | n/a | landscape or portrait setting | landscape or portrait setting |
| Release package | tar.gz, Flatpak, zip, app bundle | APK | ad-hoc-signed IPA |

Android's audio opens the device at the output's own sample rate and buffer burst, in low-latency mode with the game usage; at a rate other than the output's own the low-latency mode is not granted.

Which platforms are tested: the Linux build is built and tested in CI, with the tests that need no game data. Windows and macOS are built in CI; macOS is tested on Apple silicon (M1), the Intel build and Windows are not played there. On Android only arm64 is exercised on a device; the other ABIs and the versions down to 5.0 are built, not run. The release notes name the platforms that are untested.
