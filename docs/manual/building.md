# Building the engine

The engine is a C11 program (`engine/`) that links SDL3 and the Lua 5.4 and Monocypher sources it carries. It builds with `make` or with CMake. This page covers the dependencies, both build systems, the options, the release builds and the cross-compiles, and the Android and iOS builds in brief. Running the result is [running.md](running.md); testing is [testing.md](testing.md).

## Dependencies

| Dependency | Needed for | Notes |
|---|---|---|
| A C11 compiler (GCC or Clang) | everything | MSVC builds through CMake. |
| `make`, `pkg-config` | the Makefile build | The Makefile reads SDL3's flags from `pkg-config sdl3`. |
| CMake 3.10 or later | the CMake build | SDL3 is found with `find_package(SDL3 CONFIG)`. |
| SDL3 | the window, audio, input, clock and threads | Version 3.4 or later: the engine names gamepad types that 3.2 lacks. |
| Lua 5.4 | the content runtime | Vendored in `engine/third_party/lua/`, built with the engine. The standalone interpreter, the compiler and the `os`, `io` and `debug` libraries are left out. |
| Monocypher 4.0.2 | netplay's encryption | Vendored in `engine/third_party/monocypher/` (one source file and its header, unchanged), built with the engine. Windows links `bcrypt` for the system's randomness. |
| rcheevos 12.5.0 | RetroAchievements' achievement runtime and client | Vendored in `engine/third_party/rcheevos/` (unchanged; the disc readers, the libretro helper and the tests left out), built with the engine. |
| libcurl (Linux, optional; macOS has its own) | RetroAchievements' HTTPS requests | Not a build dependency: the system's `libcurl.so.4` is loaded at run time when present. Without it the game runs with RetroAchievements off. |
| Vulkan headers | the Vulkan back end | Optional. Nothing is linked: the Vulkan functions are loaded at run time. `make VULKAN=0` builds without the back end and without the headers. |
| [glslang](https://github.com/KhronosGroup/glslang) 16.6.0, and to build it CMake, a C++17 compiler and Python 3 | the Vulkan back end's shader effects | Fetched by the build from its release (once, with network; checked against a pinned SHA-256, `engine/glslang.cmake`) and built static with only its GLSL front end and SPIR-V writer: the Makefile into `engine/build/deps/glslang` (`engine/tools/glslang.sh`; `make clean` keeps it, `make distclean` removes it), CMake into its build directory. `GLSLANG=<prefix>` (make) or `-DGLSLANG_SRC=<tree>` (CMake) takes one already there. Not with `VULKAN=0`. |
| `curl` or `wget` | the open fonts | Optional. The build fetches three open fonts (SIL Open Font License) used where the disc's lettering is missing, checks each against a pinned SHA-256 and never stores them in git. Offline, the build goes on and the engine draws with its built-in font. |

There is no other library: the PNG, FLAC, DEFLATE, font, glTF and archive readers are the engine's own. A system without an SDL3 package builds it from its release tarball (`.github/scripts/install_sdl3.sh` does this on Ubuntu).

## Building with make

```sh
cd engine
make
./build/bust_a_groove --version
```

`make` runs a job per processor on its own; a `-j N` on the command line overrides that.

The program is `engine/build/bust_a_groove`. It finds its content scripts in `scripts/` beside the build directory (`engine/scripts/`), and the open fonts in `build/fonts/`. A binary copied out of the tree falls back to the source tree's scripts, whose path is compiled in.

Targets:

| Target | What it builds or does |
|---|---|
| `game` (default) | `build/bust_a_groove` and the tools (`build/bustpack`, `build/labeldump`, `build/fontdump`, `build/upscaledump`), then `help-check`, `fonts` and the compilation database. |
| `tests` | The tests' binaries, each the engine linked with one test. They are not part of the default build: after a change to the engine a test binary is stale until `make tests`, `make test` or `make build/test_test_NAME` links it again. |
| `all` | `game` and `tests`. |
| `pack` | `build/bustpack` alone, the tool that turns a disc into an asset pack ([running.md](running.md), "Asset packs"). |
| `build/labeldump`, `build/fontdump` | Research tools that write the disc's label sheets and a line of text through the engine's font reader as PNGs. |
| `fonts` | Fetches the open fonts into `build/fonts/` (kept when already present with the right hash). |
| `help-check` | Fits the menus' help texts to the help box in every language; an overflow is a warning, not an error. Runs again when the checker, the help data or a language's texts change. |
| `test` | Builds and runs every test, and the OpenGL back end's test once more for each OpenGL ES setting. `make test DISC=<disc tree>` adds the tests that read the disc. |
| `test-nodata` | Runs the tests that need no game data. |
| `flags` | Writes `build/.flags`, the record of the build flags. |
| `clean` | Removes `build/`. |

Every object depends on `build/.flags`, which holds the compiler, flags and libraries of the last build. A change of any of them rebuilds everything, so switching `RELEASE`, `VULKAN` or `DEBUGD` needs no `make clean`.

Two optional tools shorten a build where they are installed, and are left out of a release build's link. `ccache` goes in front of the compiler, so a file already compiled with the same text and flags (after a change of branch, a `make clean` or a return to an earlier flag set) is taken from its cache; `make CCACHE=` builds without it. `lld` links development builds on Linux in place of the compiler's default linker; `make LLD=` or `RELEASE=1` keeps the default.

Every build of the program also writes `engine/build/compile_commands.json`, the compilation database that clangd and similar tools read: each source file with the compiler and the flags this build gives it (`make compile-commands` writes it alone; `tools/compile_commands.sh`). The CMake build writes its own in its build directory.

## Build options

The Makefile takes these as variables on the command line; the CMake build takes the first two as options.

| Make variable | CMake option | Default | Effect |
|---|---|---|---|
| `VULKAN` | `BUST_VULKAN` | on | The Vulkan 1.3 back end is built in. `VULKAN=0` or `-DBUST_VULKAN=OFF` leaves it out. |
| `RETROACHIEVEMENTS` | `BUST_RETROACHIEVEMENTS` | on | RetroAchievements is built in (the vendored rcheevos; the system's HTTPS client is used at run time, nothing is linked on Linux). `RETROACHIEVEMENTS=0` or `-DBUST_RETROACHIEVEMENTS=OFF` leaves it out: no client, no request, no row in EXTRA. |
| `RELEASE` | `BUST_RELEASE` | off | A release build: no log file and no debug tools (neither EXTRA > DEBUG nor `--debug on` turns them on); the error line is off until EXTRA > DEBUG > ERROR LINE switches it on. |
| `DEBUGD` | none | 0 | The debuggable variant (`engine/src/platform/debugd.h`): gdb can attach, a watchdog reports stalls, frame pointers and exported symbols give backtraces. |
| `CC` | the compiler CMake picks | `cc` | The compiler. Its target (`$(CC) -dumpmachine`) decides the system the Makefile builds for. |
| `CFLAGS`, `LDFLAGS`, `LDLIBS` | the usual CMake variables | `-std=c11 -O2 -g -Wall -Wextra` and the libraries | Replaced when given, so a custom `CFLAGS` carries `-std=c11 -D_POSIX_C_SOURCE=200809L` itself. |
| `BUST_VERSION` | `BUST_VERSION` | the `VERSION` file, else `git describe`, else `unknown` | The version string `--version` and the log's first line print. |
| `DISC` | `$BUST_DISC` for `ctest` | `$BUST_DISC` | The disc tree the tests that read the disc use. |

The debug console's control socket is built on every POSIX target (`BUST_CONSOLE_SOCKET`) and opened at run time with `--console` ([testing.md](testing.md)). A Windows build leaves the socket out.

## Building with CMake

```sh
cd engine
cmake -B build
cmake --build build
```

CMake builds the static libraries `lua` and `bust` (every source but `main.c`), the program `bust_a_groove`, the tool `bustpack` and one executable per file in `engine/tests/`. The generator is the user's choice (Ninja, Visual Studio, Xcode). The open fonts are downloaded at configure time into `<build>/fonts/`, checked against the same pinned hashes as the Makefile's. Sources are found with a file glob, so adding a source file needs a new configure run.

`ctest --test-dir build` runs the tests; `BUST_DISC` in the environment names the disc tree for those that read it. The CMake build has no `DEBUGD` option and does not build `labeldump`, `fontdump` or `check_help`.

## Release builds

A release build is `make RELEASE=1` with the version written to `engine/VERSION` (the Makefile and `version.cmake` both read it). The release workflow does this for a tag, then runs `make RELEASE=1 test-nodata` and packages the result with `.github/scripts/package.sh`.

| Platform | Package | Build |
|---|---|---|
| Linux x86-64 | `.tar.gz` | Makefile with `LDFLAGS='-Wl,-rpath,\$$ORIGIN'` (exported in the shell, read by make): SDL3's shared library sits beside the binary in `bin/` and is found through the rpath. `scripts/` and `fonts/` are beside `bin/`. |
| Linux Flatpak | single-file `.flatpak` bundle | `flatpak-builder` from `packaging/flatpak/io.github.Keyaku.OpenGroove.yml`, on the freedesktop runtime whose SDK carries SDL3 and the Vulkan headers. The fonts are pinned sources, so the build needs no network. |
| Windows x86-64 | `.zip` with `SDL3.dll` | MSYS2 MinGW with SDL's own MinGW package. The program carries its icon and version resource (`packaging/windows/opengroove.rc`, compiled with `windres`), and the MinGW threads runtime is linked in statically, so `SDL3.dll` is the only library beside the executable. |
| macOS arm64 and x86-64 | `.zip` holding `OpenGroove.app` | The Makefile against SDL3's release framework (`LDFLAGS='-Wl,-rpath,@executable_path/../Frameworks'`); `.github/scripts/macos_app.sh` assembles the bundle with `scripts/` and `fonts/` in `Contents/Resources`. The bundle is signed ad hoc only. |
| Android | `.apk` | `ports/android/build.sh` ("Android and iOS" below). |
| iOS arm64 | `.ipa` | `ports/ios/build.sh`. |

The program locates its files from its own directory, whatever path or launcher started it: `../scripts` and `fonts/` beside the executable, or `../Resources/scripts` and `../Resources/fonts` in a macOS bundle. No package contains game data. [DISTRIBUTION.md](../../.claude/docs/engine/DISTRIBUTION.md) describes the packages, the Flatpak's permissions and the Steam use in full.

## Cross-compiling

The Makefile builds for the system its compiler targets: a Windows target drops the POSIX-only control socket and links the threads runtime statically; a macOS target adds `_DARWIN_C_SOURCE`. Build in a separate copy of `engine/`, or run `make clean` first, because `build/` is shared with the native build.

For Windows with mingw-w64, take SDL3's MinGW development package, then point `pkg-config` at it:

```sh
PKG_CONFIG_LIBDIR=<SDL3>/x86_64-w64-mingw32/lib/pkgconfig make -j CC=x86_64-w64-mingw32-gcc
```

The result, `build/bust_a_groove.exe`, runs with `SDL3.dll` from the same package beside it. Wine and Proton run it.

For macOS with [zig](https://ziglang.org) as the compiler, which carries the macOS C library headers (no Apple SDK is needed), write an `sdl3.pc` for SDL3's macOS framework and build with `CC="zig cc -target aarch64-macos"` (or `x86_64-macos`). This checks that the sources compile and link; running the result needs a Mac. [DISTRIBUTION.md](../../.claude/docs/engine/DISTRIBUTION.md) gives the full recipe.

## Android and iOS

Both ports are built from the same sources with their own scripts, which drive the platform tools directly (no Gradle, no Xcode).

- **Android:** `ports/android/build.sh` writes `build/android/bust_a_groove.apk`. It needs the Android SDK (build-tools 35 or later and CMake) and an NDK, a JDK, `curl` and `zip`; it fetches SDL3's source and the Jetpack WindowManager libraries once, each checked against a SHA-256. `ABIS="arm64-v8a armeabi-v7a x86 x86_64"` builds all four ABIs; the default is `arm64-v8a`. The minimum is Android 5.0 with OpenGL ES 3.0.
- **iOS:** `ports/ios/build.sh` writes `build/ios/OpenGroove.ipa` on Linux with LLVM (`clang`, `ld64.lld`), CMake and Ninja. It fetches an iPhoneOS SDK and SDL3's source once unless `IOS_SDK` names an SDK. The package is ad-hoc signed. The minimum is iOS 11 with OpenGL ES 3.0.

Neither package holds game data. [platforms.md](platforms.md) covers installing, the game data and the runtime paths on each; [ANDROID.md](../../.claude/docs/engine/ANDROID.md) and [IOS.md](../../.claude/docs/engine/IOS.md) are the full records.
