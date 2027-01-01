<p align="center"><img src="packaging/linux/io.github.Keyaku.OpenGroove.svg" alt="OpenGroove" width="128"></p>

<div align="center">

🇬🇧 **English** · 🇫🇷 [Français](docs/i18n/README.fr.md) · 🇩🇪 [Deutsch](docs/i18n/README.de.md) · 🇮🇹 [Italiano](docs/i18n/README.it.md) · 🇪🇸 [Español](docs/i18n/README.es.md) · 🇯🇵 [日本語](docs/i18n/README.ja.md)

</div>

# OpenGroove

An open-source engine for **Bust a Groove**, the 1998 PlayStation dance-battle game (*Bust A Move* in Japan). It plays the game from your own disc on a modern computer or phone, as close to the original as possible, with PC settings on top.

[![Get it on GitHub](https://img.shields.io/badge/Get_it_on-GitHub-181717?style=for-the-badge&logo=github)](https://github.com/Keyaku/OpenGroove/releases/latest)
[![Get it on Obtainium](https://img.shields.io/badge/Get_it_on-Obtainium-6750a4?style=for-the-badge&logo=android&logoColor=white)](https://apps.obtainium.imranr.dev/redirect?r=obtainium://add/https://github.com/Keyaku/OpenGroove)
[![Flatpak](https://img.shields.io/badge/Linux-Flatpak-4a90d9?style=for-the-badge&logo=flatpak&logoColor=white)](https://github.com/Keyaku/OpenGroove/releases/latest)

> **OpenGroove contains no game data.** You need your own copy of the original disc. Apart from the few screenshots on this page, nothing taken from the game is in this repository or in its downloads.
>
> OpenGroove is not affiliated with or endorsed by the game's rights holders. "Bust a Groove" is their trademark.

## Contents

- [Features](#features)
- [Screenshots](#screenshots)
- [Supported discs](#supported-discs)
- [System requirements](#system-requirements)
- [Ports to other hardware](#ports-to-other-hardware)
- [Getting started](#getting-started)
- [Controls](#controls)
- [Problems and questions](#problems-and-questions)
- [Building it yourself](#building-it-yourself)
- [The research behind it](#the-research-behind-it)
- [Contributing](#contributing)
- [License](#license)

## Features

OpenGroove is a new engine written from the study of the original. It reads the game's files from a copy of your disc and plays them the way the PlayStation did.

- **The whole game**: the opening, the single-player run, versus, practice, Dance View, the endings and the credits, with the original's scoring, opponents, camera, music and sound.
- **Three editions**: European, American and Japanese, each at its own speed and layout. English, French, German, Italian and Spanish on the European and American discs.
- **The original look by default**: the console's resolution, sharp pixels and dithering. Settings for higher resolutions, widescreen, smoother projection and higher frame rates.
- **Three renderers**: software, OpenGL and Vulkan, with optional shader effects (cel shading, a CRT television). Software renderer is hidden by default, as it is CPU intensive especially when scaling with resolution. Hardware renderers are programmed to leave as much work as possible to the GPUs.
- **Made to be ported**: a platform layer keeps each machine's differences out of the engine and can draw on graphics chips that have no shaders. A PSP build is in progress ([Ports to other hardware](#ports-to-other-hardware)).
- **Any controls**: keyboard, mouse, touch and game controllers, with matching button icons and near-full remapping.
- **Highlight as you press**: an option inspired by Bust a Groove 2 dims the steps you have already entered, so the ones left stand out.
- **Six save slots**, with autosave.
- **Two devices, one battle (beta)**: versus between two devices over Bluetooth, a local network or the internet, between friends and with no server ([Netplay](docs/manual/netplay.md)). Only partly tested so far: expect bugs, and please report them.
- **RetroAchievements (beta)**: the site's achievements for the game, earned on your own account in casual mode ([RetroAchievements](docs/manual/retroachievements.md)). The American disc only for now: the site has no set linked to the European or the Japanese disc yet. Linux, Android, Windows, macOS and iOS; not tried yet on the last two.
- **Mods**: custom dancers and stages, glTF models, translations and Lua scripts.

## Screenshots

The original PlayStation game, running in the pcsx-redux emulator (left), vs. OpenGroove with higher fidelity graphics (right), at the same moment of the same round.

![Xbox prompts](docs/images/compare-kity.jpg)

![Steam Deck prompts](docs/images/compare-pink.jpg)

The rendering looks: the console's dithering, no dithering and the CRT television shader.

![Dithering on (left) and off (middle), the CRT shader (right)](docs/images/looks.jpg)

In widescreen, with a DualSense controller.

![A solo in widescreen with DualSense prompts](docs/images/dualsense.jpg)

## Supported discs

| Edition | Disc code | Languages |
|---|---|---|
| Europe (PAL) | SCES-01313 | English, French, German, Italian, Spanish |
| USA (NTSC-U) | SCUS-94263 | English and Spanish on the disc; the engine offers all five European languages |
| Japan | SLPS-01232 | Japanese (with English menus) |

Other pressings are not supported, nor is *Bust a Groove 2* (yet; unsure if the foundation is the same).

Dump your disc as `.cue` / `.bin` with every track, as it is standard with PS1 ripping.
A cooked `.iso` holds neither the music nor the movies, in which case the game runs without them and warns you.

## System requirements

| | Minimum |
|---|---|
| **System** | Linux (x86-64), Windows 10 or 11 (x86-64), macOS 11 (Apple silicon or Intel), Android 5.0, iOS 11. |
| **Graphics** | OpenGL 3.3, OpenGL ES 3.0 or ES 2.0 (no shader effects on ES 2.0), or Vulkan 1.3. |
| **Memory** | ~100 MB of RAM. Video memory depends on the resolution: 50-150 MB at 720p, 100-200 MB at 1440p, 200-300 MB at 4K and up to ~1 GB at 8K (tested, not that you'd want to though). Importing a disc image needs ~220 MB of RAM while it packs: on a device with less than 512 MB, make the pack on a computer and import the pack instead ([how](docs/manual/platforms.md#android)). |
| **Storage** | 15-35 MB for the program/app and ~200 MB for the imported game in a pack; 500 MB free while a disc is imported. |
| **Disc** | Your own dump of a [supported disc](#supported-discs). |

The engine in general is well-optimized, being capable to run at 720p60 on 2016 phones. Low-end hardware (single-board computers, older phones) has not been measured yet.

| System | Status | Tested on |
|---|---|---|
| Linux | Supported | AMD graphics, discrete and integrated, all three renderers |
| Steam Deck | Expected to work (the Linux build) | Not yet on a Steam Deck |
| Windows | Experimental, unsigned | Proton on Linux only |
| macOS | Experimental, unsigned | Apple M1 (8 GB) |
| Android | Supported (arm64, armv7, x86, x86-64) | GPD XD+ (Android 16, arm64, PowerVR) |
| iOS | Experimental, unsigned | iPhone 7 (iOS 15) |
| PSP | Work in progress, [built from source](docs/manual/psp.md) | PPSSPP emulator only |

Tried it somewhere not listed? Please file a [compatibility report](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml), whether it works or not. Reports with Intel, NVIDIA, Adreno and Mali graphics are especially welcome.

## Ports to other hardware

Consoles and handhelds differ from a computer or a phone in ways that usually force a port to rewrite parts of a game: a graphics chip without shaders, one slow processor, a fixed screen, no file dialogs. OpenGroove handles these in a [platform layer](docs/manual/porting.md), so the game itself stays the same code everywhere:

- **A port is a small folder.** It answers a short list of questions about its machine, and the shared engine code adapts to the answers without naming the machine.
- **No shaders needed.** The engine prepares each frame, and the port adds a driver that passes it to the machine's graphics chip. The chip can also take over the 3D work.
- **Light on memory and processor.** Music, sounds and movies are decoded as they play, and saves are written in the background.

The **PSP** is the first port built this way: five source files on top of the shared engine. In the PPSSPP emulator it holds 60fps in rounds on every stage, with the processor at 222 MHz out of a possible 333. It has not been tested on a real PSP yet. [The PSP page](docs/manual/psp.md) explains how to build and run it, and how it uses the hardware.

## Getting started

### Installing

Download your system's file from the [latest release](https://github.com/Keyaku/OpenGroove/releases/latest):

| System | Download | Then |
|---|---|---|
| Linux | `…-linux-x86_64.tar.gz` | Unpack anywhere, run `bin/bust_a_groove` |
| Linux, Flatpak | `…-linux-x86_64.flatpak` | `flatpak install --user` the file |
| Windows | `…-windows-x86_64.zip` | Unpack, run `bin\bust_a_groove.exe` |
| macOS | `…-macos-arm64.zip` or `…-macos-x86_64.zip` | Move `OpenGroove.app` to Applications |
| Android | `…-android.apk` | Install it, or follow it in [Obtainium](https://obtainium.imranr.dev/) |
| iOS | `…-ios.ipa` | Sideload it (AltStore Classic, SideStore, TrollStore), or add the [AltStore source](https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json) to get its updates |

The Windows, macOS and iOS builds are unsigned, so their system warns on the first start. [Installing](docs/manual/installing.md) has the steps for each system, how to open an unsigned build, and how to make a ready-to-play package of your own disc for another device.

### First start

1. Start OpenGroove. A small window asks for your disc; its list at the top right picks the language.
2. Drop the disc's `.cue` (or `.bin`) on the window, or press *Browse...*.
3. The game is imported once (about a minute) and starts. Later starts go straight to the game.

On Android, the first start opens the file picker: pick the disc's `.bin`. On iOS, copy in a pack made by the desktop version ([Installing](docs/manual/installing.md)).

Each edition you own can be imported the same way and switched under OPTIONS > SYSTEM > GAME DATA.

## Controls

| | |
|---|---|
| **Keyboard** | Arrows to move; Space, Z, X and C for the four move buttons; Enter to confirm, Esc to go back, P to pause. Two players can share a keyboard. |
| **Controllers** | Plug in any gamepad; its own button symbols should appear on screen. |
| **Mouse and touch** | The menus work with a pointer or a finger. |

Every key and button can be changed under OPTIONS > CONTROLS.

## Problems and questions

- **Something broken, or different from the original:** a [bug report](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml).
- **An idea:** an [improvement request](https://github.com/Keyaku/OpenGroove/issues/new?template=2_improvement.yml).
- **Questions and help:** [Discussions](https://github.com/Keyaku/OpenGroove/discussions).
- **A security problem:** report it privately, as [`SECURITY.md`](SECURITY.md) explains.

The game writes its log to the terminal it is started from, and `bust_a_groove --version` prints the version to quote in a report. Where each system keeps the settings and saves: [Installing](docs/manual/installing.md#where-things-are-kept).

## Building it yourself

You need a C11 compiler, `make`, SDL3 and the Vulkan headers; the first build also fetches and builds glslang, the Vulkan renderer's shader compiler, which needs CMake, a C++17 compiler and Python 3 (`make VULKAN=0` needs none of these).

```sh
cd engine
make                             # build/bust_a_groove
./build/bust_a_groove            # run it
make test-nodata                 # the tests that need no game data
```

[Building](docs/manual/building.md) covers the dependencies per system, CMake, release builds and cross-compiling; [the manual](docs/manual/README.md) covers the rest.

## The research behind it

The repository also holds the reverse-engineering work the engine rests on.

| Directory | Contents |
|---|---|
| [`engine/`](engine/README.md) | The engine in C11: sources, content scripts, tests. |
| [`docs/manual/`](docs/manual/README.md) | The engine's documentation: building, running, architecture, content, mods. |
| [`.claude/docs/`](.claude/docs/README.md) | The research record: how the game works and how the engine reproduces it, with the data behind each fact. |
| [`decomp/`](decomp/README.md) | A readable C reconstruction of the original's code, with symbol tables and edition maps. |
| [`tools/`](tools/README.md) | Research and maintenance tools: disc extraction, model export, emulator tracing, checks. |

## Contributing

Contributions are welcome: code, research, testing on your system, translations. Read [`CONTRIBUTING.md`](CONTRIBUTING.md) first; above all, never commit anything taken from the game. The [code of conduct](CODE_OF_CONDUCT.md) applies everywhere.

## License

Copyright (C) 2026 António Sarmento and the OpenGroove contributors.

OpenGroove is free software under the [GNU General Public License, version 3 or later](LICENSE). The license covers this repository's code and documentation only, not the original game or anything extracted from it. Third-party components and their licenses are listed in [`NOTICE.md`](NOTICE.md).
