# Notice

## OpenGroove

Copyright (C) 2026 António Sarmento and the OpenGroove contributors.

OpenGroove is free software: you can redistribute it and modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [`LICENSE`](LICENSE).

This covers the code, tools and documentation in this repository. It does not cover the original game or any data extracted from it.

## The original game

Bust a Groove (1998) and its name, characters, music, art and code belong to their rights holders. OpenGroove is an independent reimplementation written from reverse-engineering documentation. It contains none of the game's code or data, is not affiliated with or endorsed by its owners, and works only with a disc the user owns. "PlayStation" is a registered trademark of Sony Interactive Entertainment Inc.

## Third-party software

| Software | Licence | How it is used |
|---|---|---|
| [Lua](https://www.lua.org) 5.4 | MIT (`engine/third_party/lua/LICENSE`) | Source bundled in `engine/third_party/lua`, built into the engine |
| [Monocypher](https://monocypher.org) 4.0.2 | BSD-2-Clause or CC0-1.0 (`engine/third_party/monocypher/LICENCE.md`) | Source bundled in `engine/third_party/monocypher`, built into the engine: netplay's encryption |
| [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) 1.8.0 | MIT (the notice in `engine/third_party/qrcodegen/LICENSE` and at the head of each file) | Source bundled in `engine/third_party/qrcodegen`, built into the engine: a friend link drawn as a QR code |
| [miniupnpc](https://miniupnp.tuxfamily.org) 2.3.5 | BSD-3-Clause (`engine/third_party/miniupnpc/LICENSE`) | Source bundled in `engine/third_party/miniupnpc`, built into the engine: the router asked to forward the friends' UDP port |
| [glslang](https://github.com/KhronosGroup/glslang) 16.6 | BSD-3-Clause, with parts under BSD-2-Clause, MIT, Apache-2.0 and GPL-3.0 with the Bison exception (its `LICENSE.txt`) | Fetched and built by the engine's build (`engine/glslang.cmake`), linked statically into a Vulkan build: it compiles the shader effects' GLSL; its licence ships in each package |
| [SDL3](https://libsdl.org) | zlib | Linked dynamically for the window, audio and controllers; shipped as `SDL3.dll` in the Windows archive and `libSDL3.so.0` in the Linux one; fetched by the Android build |
| [AndroidX](https://developer.android.com/jetpack/androidx) (Jetpack WindowManager, core and their dependencies) | Apache-2.0 | Fetched by the Android build and shrunk into the APK (`.claude/docs/engine/ANDROID.md`) |
| [Kotlin standard library](https://kotlinlang.org) and [kotlinx.coroutines](https://github.com/Kotlin/kotlinx.coroutines) | Apache-2.0 | The same: WindowManager's runtime, in the APK |
| [Pillow](https://python-pillow.org) | MIT-CMU (HPND) | Python tools only |
| [NumPy](https://numpy.org) | BSD-3-Clause | Python tools only |
| [trimesh](https://trimesh.org) | MIT | Python tools only (glTF export) |

The DEFLATE, PNG and FLAC readers and writers in `engine/src/pack/` are the project's own.
