# Distribution and the asset pack

How the engine is released (archives per platform, Steam considerations), and how the user's own disc becomes an asset pack with `bustpack`: what the pack holds, its file format, the tool's commands, its verification and the application icons. The engine ships as source plus CI-built archives (`.github/workflows/release.yml`). No archive contains game data: the user supplies their own disc (`README.md`).

## Platforms

| Platform | Archive | Notes |
|---|---|---|
| Linux x86-64 | `OpenGroove-<tag>-linux-x86_64.tar.gz` | Built and tested (`make test-nodata`) in CI. Carries SDL3 (`bin/libSDL3.so.0`, the binary's rpath `$ORIGIN`). |
| Windows x86-64 | `OpenGroove-<tag>-windows-x86_64.zip` (MSYS2 MinGW build, `SDL3.dll` included) | Built in CI, not run on Windows. The program carries its icon and version information (`packaging/windows/opengroove.rc`, linked through the compiler's `windres`). SDL3 is SDL's own MinGW package, not MSYS2's, whose `SDL3.dll` needs `libiconv-2.dll`; `package.sh` fails when the program or `SDL3.dll` names a library that is neither Windows' own nor in `bin/`. |
| macOS arm64 and x86-64 | `OpenGroove-<tag>-macos-<arch>.zip` holding `OpenGroove.app` | Built by the release workflow alone; tested on Apple silicon (M1), the x86-64 build not run on a Mac. The bundle (`.github/scripts/macos_app.sh`): the program in `Contents/MacOS`, `scripts/` and `fonts/` in `Contents/Resources`, SDL3's release framework in `Contents/Frameworks` (the binary's rpath `@executable_path/../Frameworks`), `packaging/macos/Info.plist` and the icon; signed ad hoc only (not notarised: Gatekeeper asks on the first start). |
| Linux Flatpak | `OpenGroove-<tag>-linux-x86_64.flatpak` (a single-file bundle: `flatpak install --user <file>`) | Built with `flatpak-builder` from `packaging/flatpak/io.github.Keyaku.OpenGroove.yml`; the release job runs it in Flathub's builder image. Below. |
| Android (arm64-v8a, armeabi-v7a, x86, x86-64) | `OpenGroove-<tag>-android.apk` | Built in CI and signed with the release key when its secrets are set (`ANDROID.md` "Releases"); the game data stays out of it. |
| iOS (arm64) | `OpenGroove-<tag>-ios.ipa` | Built in CI on Linux, ad-hoc signed: a sideloading tool signs it again on install (`IOS.md`). |
| AltStore / SideStore source | `altstore-source.json` | Written by the publish job when the `.ipa` is there (`.github/scripts/altstore_source.py`); its stable URL is `releases/latest/download/altstore-source.json`. |

The program finds its files from its own directory (SDL's base path, `paths.h` `bust_exe_dir`, whatever path or launcher started it): `../scripts` and `fonts/` beside it (the archives, the Flatpak's `/app`), or `../Resources/scripts` and `../Resources/fonts` (a macOS bundle). A player's start with no disc named and none remembered opens the disc window ("The first start").

The release notes say which platforms are untested (`.github/scripts/release_notes.sh`).

The Linux job gates `publish`; a failed job of another platform leaves its file out. `publish` creates the release (`gh release create`, title and notes from `release_notes.sh`); when it exists already (a job rerun after the release is out, `gh run rerun <run> --failed`, which runs `publish` again) it attaches every file the run built with `gh release upload --clobber` and leaves the title and notes as they are.

## Cross-compiling from Linux

The release workflow builds with `RELEASE=1` (`-DBUST_RELEASE`): the debug tools and the error line are off until EXTRA > DEBUG or `--debug on` (`TESTING.md` "Debug tools"). The Makefile reads the compiler's target (`$(CC) -dumpmachine`), so a cross-compiler builds for its own system: Windows leaves out the POSIX-only control socket, macOS adds `_DARWIN_C_SOURCE`. Build in a separate copy of `engine/` (or `make clean` first): `build/` is shared with the native build.

- **Windows** (mingw-w64): take SDL3's MinGW development package from its release page (`SDL3-devel-<version>-mingw.tar.gz`), then `PKG_CONFIG_LIBDIR=<SDL3>/x86_64-w64-mingw32/lib/pkgconfig make -j CC=x86_64-w64-mingw32-gcc`. The result, `build/bust_a_groove.exe`, runs with `SDL3.dll` (from the same package) beside it and nothing else: a Windows build links MinGW's threads runtime in (`-Wl,-Bstatic -lwinpthread`, the Makefile), since the release zip ships `SDL3.dll` alone. Proton or Wine runs it ("Windows builds under Proton").
- **macOS** ([zig](https://ziglang.org), which carries the macOS C library headers, so no Apple SDK is needed): take SDL3's macOS release (`SDL3-<version>.dmg`, unpacked with `7z x`), write a `sdl3.pc` whose `Cflags` are `-F<dmg>/SDL3/SDL3.xcframework/macos-arm64_x86_64` and whose `Libs` add `-framework SDL3`, then `PKG_CONFIG_LIBDIR=<its directory> make -j CC="zig cc -target aarch64-macos -I<a copy of the Vulkan headers>" LDFLAGS='-Wl,-rpath,@executable_path/../Frameworks'` (or `x86_64-macos`; the copy holds only `vulkan/` and `vk_video/`, since the whole `/usr/include` would bring Linux headers in), and `.github/scripts/macos_app.sh` assembles the bundle from it. This checks that the sources compile and link for macOS; running the result needs a Mac. zig's clang makes the date macros an error (`-Wdate-time`); `renderer_bench.c`, whose build stamp keys the benchmark's result, silences it there.

For a build with Vulkan, glslang must be the target's too, built before `make` with the target's C++ compiler (the Makefile hands on `CC` alone): `CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++ sh tools/glslang.sh build/deps -DCMAKE_SYSTEM_NAME=Windows`, and `CC="zig cc -target aarch64-macos" CXX="zig c++ -target aarch64-macos" sh tools/glslang.sh build/deps -DCMAKE_SYSTEM_NAME=Darwin -DCMAKE_OSX_ARCHITECTURES= -DCMAKE_AR=<zig ar> -DCMAKE_RANLIB=<zig ranlib>` (two one-line scripts). The Windows compiler needs the same copy of the Vulkan headers on its `-I`.

## The first start

A player's start with no disc named and none remembered opens the disc window (`app/disc_setup.[ch]`, a 480 x 270 frame in a 960 x 540 window, the software renderer, the open fonts' title): drop the disc's `.cue` / `.bin` (or `.iso`, or a pack) on it or press BROWSE (the system's file dialog, a portal under Flatpak), or pick a disc already imported from its list (its edition, size, and UP TO DATE when its content scripts are this engine's version, `content/version.lua` against `bust_content_version`). Esc quits. A list at the top right picks the language (English, Français, Deutsch, Italiano, Español, the disc's five, and 日本語, the port's text in Japanese: `LANGUAGES.md` "Japanese"; without a settings file the system's first preferred language where it is one of the six, `bust_platform_system_language`, else English): the window's sentences change at once (`LANGUAGES.md` "Sentences"), and a language chosen is saved to the settings file, so the game starts in it.

**Nothing is asked but the disc.** A first start (no settings file) takes the system's first preferred language where it is one of the six, else English (`bust_system_language`, `app/disc_setup.c`; `main.c` `boot_assets` does the same for a start without the window, Android's included, and writes it to the settings), and every import makes the smaller pack (the songs and movies through their coders; `bustpack --quick` still makes the quick one). The progress screen says the language can be changed in the options at any time (Android's import notice: `import.language`, THE LANGUAGE CHANGES IN OPTIONS > SYSTEM).

**The import** (`bust_disc_import`): the image's serial names its edition (`bust_disc_identify`: SYSTEM.CNF's BOOT line, the executable on the disc) before anything is extracted, so an edition already imported asks first: MAKE IT AGAIN or KEEP IT (the default KEEP for an up-to-date pack, MAKE IT AGAIN for an older one); KEEP plays the existing pack at once. Otherwise the image is extracted to `<packs>/.import.tree`, packed to `<packs>/<boot file>.bustpak.part` with a progress bar (`bust_disc_pack`: the bar is the whole work by its steps' measured shares of the time, `disc_pack.c` `step_share`, and the step is named: the graphics and sounds, the movies, the songs, the finish), renamed over the edition's pack (a failure keeps the old one) and the tree removed. The packs live in `<data dir>/packs/` (`BUST_PACKS_DIR` over it), one per edition: `SCES_013.13.bustpak`, `SCUS_942.63.bustpak`, `SLPS_012.32.bustpak`.

**The default:** the pack chosen or made is written to `<data dir>/last_disc`, so later starts play it with no window; a remembered pack or disc that is gone is forgotten and the window opens again. After an import the program starts again on the new pack (packing loads the disc's content in the process, as the Android import restarts the app). `--choose-disc` opens the window first (GAME DATA's IMPORT GAME DATA uses it on a desktop: `SETTINGS.md` "GAME DATA"); there Esc goes back to the remembered disc. A disc or pack named on the command line, `--headless`, an automation script, `--shot` and `BUST_NO_PICKER` skip the window; a `.cue` named on the command line is extracted to a tree (`<data dir>/discs/`).

**Automation:** `BUST_SETUP_DROP=FILE` drops a file on the window's first frame (an import then logs `setup: imported PATH` and exits instead of starting again), `BUST_SETUP_REPLACE=yes|no` answers the already-imported question, `BUST_SETUP_SHOT=FILE.png` writes the window's first frame and closes it, `BUST_SETUP_LANG=N` picks language N on the first frame.

## The packs' folders

`app/packs.[ch]`. Every system looks for packs in the same way, in up to four folders of the app's own (`bust_packs_dirs`): the packs' folder `<data dir>/packs/` (`BUST_PACKS_DIR` over it), where an import writes, then the folders of `BUST_PACKS_EXTRA` (':' between them, ';' on Windows). A platform's start-up sets both: Android its own `Android/data/<package>/files/packs/` and its OBB folder (`ANDROID.md`), iOS `Documents/packs/` and `Documents/` (`IOS.md`). After them comes the one folder the player chose (`SETTINGS.md` "GAME DATA"): on a desktop a path, kept as the one line of `<data dir>/packs_folder` (`bust_packs_folder`, `bust_packs_folder_set`; `BUST_PACKS_FOLDER` over it); on Android a document tree the system keeps (`ANDROID.md`). Each pack carries its place (`bust_pack_info.place`: `BUST_PACK_PLACE_OWN` or `BUST_PACK_PLACE_FOLDER`).

- **What is a pack there:** a name ending in `.bustpak` or `.obb`, or `game.pack` (a prepared package's), not starting with a dot, that is itself a regular file of 32 bytes or more (`lstat`: a link is not followed, a directory is passed over) and that `bust_pack_open` takes (the `BUSTPAK1` header, the table of contents against its CRC). A folder must be an absolute path and a directory; one that is missing, relative or unreadable gives no packs. At most 256 names of a folder are looked at and 16 packs listed; a file reached twice (a hard link, one folder named twice) is listed once, by device and inode.
- **A copy is listed once.** Two files of one content (the same edition, content version, fingerprint and size: a pack imported and the same pack in the chosen folder, an OBB and its copy) are one row, the first found kept: the app's own folders are read before the chosen one, so the imported one stays. The kept row is the played one when either file is. `bust_packs_folder_count` counts the chosen folder's packs with its copies, which is what decides whether a chosen folder holds any. A folder that opens its files by name but refuses to be listed is asked for the names of `BUST_PACKS_NAMES`.
- **Nothing is run.** The scan reads the header, the table of contents and the data entry `content/version.bdat`; no entry is executed, and no script of a pack runs before the pack is the one played (then in the content's sandbox, `CONTENT.md`).
- **What is read of a pack** (`bust_pack_info`): the edition, by the boot file it holds (`file/SCES_013.13`, …); the content version (`content/version.bdat`) and whether it is this engine's (`current`); the size; the fingerprint, which is the header's CRC of the table of contents (`bust_pack_fingerprint`; the table holds every entry's name, size and CRC, so it stands for the whole pack); and the origin.
- **The origin:** ORIGINAL when the fingerprint, edition and content version are a row of `app/known_packs.inc` (the packs this engine's packer makes from the three editions' discs, the smaller and the quick form of each, and the same six as it made them before the movies' entries were chunked; `bustpack info FILE` prints a pack's row, and `test_game_data` fails when the disc it is given makes a pack that is not listed, which is when the table is made again: after a change of the packer or the content version); MODDED when the pack holds a boot file and entries under `mod/<name>/`; MOD when it holds such entries and no boot file (not a disc: its row cannot be played); UNKNOWN otherwise (a pack of another engine version, of a disc dump that differs, or changed by hand). `fair` says a MODDED or MOD pack's files are all of the kinds that leave the play alone (`bust_modfiles_rel_fair`, `RETROACHIEVEMENTS.md` "The game's part"). The entries under `mod/` are recognised and judged; the engine does not load them.
- **The pack played:** the one named (`--pack`, `BUST_PACK`), else the one in `<data dir>/last_disc`, else on a phone the scan's pick (`bust_packs_pick`: the first pack of this content version in the table's order, else the first of any). The table's order is the app's own packs before the chosen folder's, then by edition (PAL, NTSC-U, JA), this content version first, then the path. The platform's empty disc directory (`BUST_NODATA`) is never written to `last_disc` and is passed over when found there.

`tests/test_packs.c` makes the folders with packs of every kind, a link, a directory, a file of another suffix and junk, an unlistable folder, and a chosen folder with copies of the app's packs beside packs of its own; `tests/test_game_data.c` runs the game on a disc's quick pack beside two others and chooses one in the page.

## Flatpak

`flatpak-builder --user --install --force-clean build-flatpak packaging/flatpak/io.github.Keyaku.OpenGroove.yml` from the repository's root builds the checkout (a `dir` source that skips `proprietary/`, `.git` and the local build products) on the freedesktop 26.08 runtime, whose SDK carries SDL3 (3.4: 25.08's 3.2 lacks gamepad types the engine names) and the Vulkan headers. The open fonts are pinned sources with the hashes of `engine/tools/fetch_fonts.sh`, so the build needs no network. The sandbox reads the home directory and removable media (`--filesystem=home:ro`, `/run/media`, `/media`: a `.cue` names its `.bin` beside it, which a single-file portal grant would not open). The file dialog and a drop still hand over the document portal's copy (`/run/user/<uid>/doc/<id>/<name>`, the chosen file alone, so a `.cue`'s `.bin` is missing there): the setup window takes the copy's host path from its `user.document-portal.host-path` attribute when the sandbox reads that path (`sdl.c` `bust_platform_host_path`), and sees every device for the pads. Settings and the extracted data go to `~/.var/app/io.github.Keyaku.OpenGroove/`. The desktop entry, the AppStream metadata and the icon (an original drawing, `packaging/linux/`) pass `desktop-file-validate` and `appstreamcli validate`.

## Prepared packages

`bustpack bundle` makes one ready-to-play package for a system from that system's release download and the player's pack (`engine/tools/bustpack/bundle.c`). It holds game data: the player's own, never published (the releases carry the engine alone).

```
bustpack bundle --release <release download> (--disc <image> | --pack <file>) --out <file> [--quick]
                [--stub <installer>] [--keystore <file> --ks-alias <name> [--ks-pass <spec>] [--key-pass <spec>]]
```

The system is the download's (its name and its entries): `.tar.gz` Linux, a `.zip` with `*/bin/bust_a_groove.exe` Windows, a `.zip` with `OpenGroove.app/Contents/` macOS, `.apk` Android, `.ipa` iOS. `--disc` packs the disc first (removed after); the version is the download's name's (`OpenGroove-<version>-<system>`).

| System | Package | Where the pack goes | First start |
|---|---|---|---|
| Linux | the installer + a zip (`.run`) | `pack/<boot file>.bustpak` in the archive | the installer (below) |
| Windows | the installer + a zip (`.exe`) | the same | the installer (below) |
| macOS | the release `.zip` plus `OpenGroove.app/Contents/Resources/game.bustpak` | the app's bundle | `bundled_pack.c` copies it to `<data dir>/packs/<boot file>.bustpak` and writes `last_disc` (`main.c` `boot_disc`, before the remembered disc is read) |
| iOS | the release `.ipa` plus `Payload/*.app/game.bustpak` | the app's bundle | `ios.c` copies it to `Documents/game.pack` before the pack lookup |
| Android | the release `.apk` plus `assets/game.bustpak` (stored, 4096-aligned), signed again | the APK's assets | `main.c` `import_pass` starts the import with the source `bundled:` instead of opening the picker: `game_import.c` copies the asset (COPYING, MB of MB) into the OBB `main.1.<package>.obb`, then the app restarts on it |

- **Copied entries:** a `.zip`, `.ipa` or `.apk` is written as the release's bytes up to its directory (an APK's signing block, found by `APK Sig Block 42` before the directory, left out), then the new entry, then the old directory plus the new record. Every old entry keeps its offset and alignment. Entries are dated 1980-01-01, so the package's bytes depend only on its inputs. No ZIP64: a package stays under 4 GiB.
- **Installed once, kept by updates:** the copy is skipped when the destination already has the source's size. The plain release's own updates keep the data, since it sits where the plain build reads it; the bundled copy stays in the app (about 210 MB twice on a phone or a Mac).
- **Android signing:** any change voids an APK's signature, so the package is signed again by `apksigner` from the newest `$ANDROID_HOME/build-tools/*` (v1 to v3, no v4 `.idsig`). Signed with the release key, it installs over the release and takes its updates; signed with another key, the release must be uninstalled first and later releases will not install over it. `--ks-pass` / `--key-pass` take apksigner's forms (`pass:`, `env:`, `file:`); without them apksigner asks on the terminal. Checked: `apksigner verify` and `zipalign -c -p 4` pass on a bundled release APK.
- **macOS:** adding a file breaks the bundle's ad-hoc seal. The program's own signature is intact, so the app runs once the quarantine is removed (the same step an unsigned download needs, `installing.md`); `codesign --force --deep -s - OpenGroove.app` on a Mac seals it again. Inferred, not run on a Mac.

### The installer (`engine/tools/setup/main.c`)

`opengroove-setup` is plain C with the system's interfaces only (POSIX; on Windows Win32, `IShellLinkW` and the registry), built by `make setup` for the host and, with `x86_64-w64-mingw32-gcc`, for Windows (`build/setup/opengroove-setup[.exe]`; `bustpack` takes them from `setup/` beside itself unless `--stub` names one). The package is the program followed by a zip whose offsets count from the file's start, so any zip tool also opens it and checks it. The entries are stored and each is checked against its CRC-32 as it is written.

| Entry | What it is |
|---|---|
| `setup.txt` | `version=`, `edition=` (`PAL`, `NTSC-U`, `JA`), `pack=` (the pack's file name), `program=` (the game under `app/`) |
| `app/...` | the release's tree, its top directory dropped; Unix modes kept from the tar |
| `pack/<boot file>.bustpak` | the pack |
| `icon.png` | Linux: 256 px, the logo from the pack (`icons.h`) |

| Step | Linux | Windows |
|---|---|---|
| Program | `$XDG_DATA_HOME/OpenGroove/` | `%LOCALAPPDATA%\Programs\OpenGroove\` |
| Pack, `last_disc` | `<data dir>/packs/`, `<data dir>/last_disc`, the data directory as `paths.c` makes it (`XDG_DATA_HOME`, else `HOME`, then `USERPROFILE` on Windows, `/.local/share/bust_a_groove`) | the same |
| Menu | `$XDG_DATA_HOME/applications/io.github.Keyaku.OpenGroove.desktop` (an Uninstall action; passes `desktop-file-validate`) | Start menu `OpenGroove.lnk`; `HKCU\...\Uninstall\OpenGroove` (Settings > Apps) |
| Asks | nothing (opening the package is the consent; errors also through `kdialog` or `zenity` when one exists) | a Yes / No box naming both places; `--yes` skips it |

The tree is written to `<program>.new` and swapped in, so a failed install leaves the old one whole; the program's directory gets the installer without its archive (`opengroove-setup`, the uninstaller) and `installed.txt` (the pack, the menu entry, `last_disc`). `--uninstall` removes the directory, the menu entry and the pack, and `last_disc` when it names that pack; settings and saves stay. On Windows a running program cannot delete its own file, so the uninstaller copies itself to `%TEMP%` and that copy does the work (the directory passed in `OPENGROOVE_UNINSTALL_FROM`), retrying for 10 s while the first one exits. `--no-launch` installs without starting the game.

Checked on Linux with scratch XDG directories: install, a second install over it, the installed game starting on the pack (`disc: PAL`), the pack byte for byte, uninstall. The Windows installer is built and its package checked as a zip (entries inflated from the release and the pack byte for byte); it has not been run on Windows.

## Windows builds under Proton

Proton (or Wine) can stand in for Windows: the CI's Windows zip runs under Proton / `umu-run` on Linux with the dummy SDL drivers (`SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`) and `--headless --frames N` against a disc tree. That checks that the binary starts, finds `scripts/` and `SDL3.dll`, reads a disc and renders a frame; it does not replace a play test (timing, audio latency, controller hot-plug). The disc-dependent part cannot run in public CI.

## Steam

- A Linux archive runs natively under Steam on Linux and the Steam Deck when added as a non-Steam game; the Steam Linux Runtime container is the portable target (build against its SDK if system-library mismatches appear). A Windows archive runs under Proton.
- Steam Input presents pads to SDL3 as gamepads, which the engine already uses (`src/platform/pad.c`; `CONTROLLERS.md` "Steam Input"); the face-button layout adapts to the pad family and confirm / back swap under the Japanese layout setting.
- The Steam overlay reads the keyboard and mouse only through Xlib: `gameoverlayrenderer.so` hooks Xlib's event calls, `dlsym`, `glXSwapBuffers`, EGL and the Vulkan swapchain, and nothing of Wayland's input. SDL 3.4 picks Wayland first on a compositor with `fifo-v1`, where the overlay would draw but never see Shift+Tab, and with it open keys and clicks would still reach the game. So on Linux, when `LD_PRELOAD` names `gameoverlayrenderer`, the engine asks SDL for `x11,wayland` (XWayland on a Wayland desktop); `SDL_VIDEO_DRIVER` in the environment overrides it (`src/platform/sdl.c` `video_driver_hint`). The log names the driver in use (`video: x11`).
- Configuration and saves go to `$XDG_CONFIG_HOME/bust_a_groove/` (Linux) or `%APPDATA%` (Windows, so inside the Proton prefix); neither depends on the install directory.
- The game needs the user's own disc image. The non-Steam shortcut route needs nothing from Valve.
- Every build keeps its run's log for a player to share: every log line also goes to `<state dir>/last_run.log` (`~/.local/state/bust_a_groove/` on Linux, `~/.var/app/io.github.Keyaku.OpenGroove/.local/state/bust_a_groove/` under Flatpak; under Proton inside the prefix; Android and iOS: `log.txt`, `ANDROID.md`, `IOS.md`), written over at each start, flushed a line at a time, so a run that hangs leaves its last lines, and at most 1 MB a run (`util/bust_a_groove.c` `LOG_FILE_MAX`). A normal run writes a few KB: a battle's log is about 1 KB. A non-Steam shortcut's run quits on Steam's stop (SIGTERM, SDL's quit event) within two seconds.

## Overview

One tool, `bustpack` (`engine/tools/bustpack/main.c`), reads the user's own disc image once and writes a single asset pack. The building itself is the engine's (`src/app/disc_pack.[ch]`: `bust_disc_resolve` extracts an image to a temporary tree, `bust_disc_pack` writes the pack with a progress callback, `bust_disc_tree_remove` removes the tree exactly), so a port can build the same pack in the app from the player's own image. The engine runs from that pack alone, or from an unpacked disc tree; both are read through the same asset layer (`format/assets.[ch]`), so a pack-run frame is byte-identical to a disc-run frame.

```
disc image (.bin/.iso/.cue)  --bustpack-->  game.bustpak  --engine-->  the game
   DFS DBI BPE TIM VAB                      the disc's own bytes, deflated or through
   XA STR  the EXE's tables                 the engine's coders; the content scripts
```

- The pack holds copyrighted game content. It is a build product: **never committed, never published**. The repo commits the tool and the engine, not a pack.
- The engine decodes PNG, FLAC, DEFLATE, the songs' coded sound and the movies' coded frames with readers of its own (`src/pack/`: `inflate`, `png`, `flac`, `pack`, `texture_png`, `crc32`, `cdsector`, `xacodec`, `mdcodec`, `movie`), so it keeps the rule of libm and the standard library only. The inflate reads the codes of ten bits or fewer by one table lookup from a 64-bit bit buffer (the longer ones bit by bit): about 300 MB of output a second on a desktop where the bit-by-bit decoder gave 85, which is a movie's 7 MB in 23 ms and a tenth of the CPU time of a start into a battle from a pack. The matching encoders (`deflate`, `png`, `flac`, `xacodec`'s, `mdcodec`'s) are in the engine too: a pack is built on the device where the disc is imported.
- Textures, meshes, clips and camera bins are stored as the legacy bytes, deflated (a texture is the disc's TIM: the pack's reader decodes it with the tree's `bust_tim_decode`, so a pack and a tree are one path for a picture); the sound banks' tables are text; movies and the XA songs are stored as the disc's sectors in a packed form that gives every byte back ("Sectors, the songs' sound and the movies' frames"). The legacy readers (`src/format/`: `formats.c` for DFS_, BPE_, TIM, VAB and SEDT, `texture.c`, `xa.c`, `music.c`, `str.c`, `mdec.c`, `discimg.c`, plus the model and stage decoders) therefore stay in the game binary: they also serve an unpacked tree, the packer and the comparison tests.
- Disc images: `--disc` takes a disc tree or an image (`.cue`, raw `.bin`, cooked `.iso`; `src/format/discimg.[ch]`, `.claude/docs/formats/DiscImage.md`). A cooked `.iso` has no XA music or movies (their Form 2 sectors are cut to 2048 bytes); the pack then lacks them, with a message. An image is extracted only when its serial is the game's (`bust_disc_identify`: SYSTEM.CNF's BOOT line naming exactly one edition's executable, which the root holds); any other stops with `is not the game's disc`. The `.bin` a `.cue` names is taken by its FILE entry exactly.

## What goes in the pack

Every texture and clip is converted so that the engine sees exactly the values it saw from the disc.

| Source | Pack form | Lossless because |
|---|---|---|
| TIM, 4/8-bit with CLUT | index plane as an 8-bit grayscale PNG, plus the palette bank as an RGBA PNG (one row per CLUT row) | the indices are stored as they are; each 15-bit colour is stored as its 8-bit expansion (bit replication, reversible), a fully transparent texel as alpha 0, a texel with the semi-transparency bit as alpha 254 (`pack/texture_png.h`) |
| TIM, 16-bit | RGBA PNG, same colour and alpha rule | as above |

Those two rows are an older pack's textures and a mod's (`mod_files.h`), which the engine still reads, and what `bustpack unpack` writes for a texture. A pack made now holds the TIM itself (`NNN.tim`, deflated): the same bytes, with nothing to map. The PAL disc's 2053 texture entries are 258 distinct TIMs, 5.6 MB of bytes and 1.56 MB deflated (0.4 MB less than their PNGs took; of the same 258, LZMA would make 1.37 MB one by one and 1.21 as one block, row filters before DEFLATE 1.75, and a modelled context-mixing image coder about 1.05, at most 0.3 % of the pack); `bustpack verify` compares each with the disc's bytes.
| VAG (the sound-effect banks) | each clip's own SPU-ADPCM blocks, deflated (16 bytes for 28 samples: a third of the samples' FLAC), with a text file for the clip names, rates, loop starts and the cue table | the same bytes, played by the same decoder |
| meshes, clips, camera bins, anything else in a DFS / BPE | the entry's bytes, deflated | the same bytes |
| XA ADPCM (the 40 songs) | each song's own raw sectors, in 64-sector chunks (`xa/songNN.xac`): the bytes a sector's own content gives back left out, the sound coded by a coder made for it, the rest deflated; FLAC of the decoded PCM only with `--music flac` | the same bytes as the disc, played by the same decoder |
| STR movies | the file's raw sectors in chunks of a second: each chunk's sectors in their packed form, deflated, and the video frames' bitstreams through the frame coder (`cds/STR/...`, stored: the player reads a chunk at a time) | the same bytes |
| BIN1, the EXE, the boot file | the file, deflated | the same bytes |
| the content scripts | `content/<path>` (deflated), generated from the disc at pack time (`.claude/docs/engine/CONTENT.md`); the generation reads the engine's own data (`scripts/data`, e.g. `art/intl` for the menus' font, `content/language-e/fonts/`), found beside the program (`app/paths.h` `bust_engine_dirs_init`, the game and `bustpack` alike), so a pack is the same byte for byte whatever directory it is made from: a PAL `.bin` and its extracted tree give the same pack, 194,062,403 bytes | |

A modern image tool or audio player opens every PNG and FLAC in `bustpack unpack`'s output; a texture's TIM is converted to its PNGs there (`NNN.png`, `NNN.pal.png`). The original's clips are not among them: FLAC is the form of a clip that has no ADPCM blocks (custom content), and of a pack made before the blocks were stored, which the engine still reads.

### Names

| entry | holds |
|---|---|
| `arc/<disc path>/index` | text: `BUSTARC 1`, then one line per entry `<n> tex\|snd\|raw <rawsize>`; a texture's line continues with its TIM flags and VRAM rectangle `<tim flags> <x> <y> <w> <h>` (halfwords and lines), which the PNGs do not hold |
| `arc/<path>/NNN.tim` | a texture entry: the disc's TIM, deflated |
| `arc/<path>/NNN.png`, `NNN.pal.png` | a texture entry of an older pack: the index plane or RGBA image, and the palette bank of an indexed one |
| `arc/<path>/NNN.snd` | a sound entry's text: one `<name> <rate> <loop start>` line per clip (`-1` plays once; the VAG block flags 4 / 3, `.claude/docs/mechanics/Cues.md` "The crowd ambience"), then the cue table `cue <id hex> <clip> <rate> <volume> <bank>` |
| `arc/<path>/NNN.<k>.flac` | clip k of that sound entry |
| `arc/<path>/NNN.raw` | any other entry: legacy bytes, deflated |
| `file/<path>` | plain files: `BIN1/*`, the boot files `SCES_013.13` and `SCUS_942.63` (and `STR/*.STR` in an older pack) |
| `cds/<path>` | a file of raw CD sectors: `STR/*.STR`, as a movie's chunked entry ("MOV2", stored, below), or as an older pack holds it, deflated: the whole entry ("MOV1": the packed form and the frames' stream) or the packed form alone ("CDS1"). The engine unpacks it without the EDC and ECC (its players read the data alone); `bustpack verify` and `unpack` with them (`bust_assets_set_exact`), `unpack` writing it as `file/<path>` |
| `xa/songNN.xac` | song NN: `XAC4`, the sector size, the sectors, the sectors a chunk (64), the chunk count, the largest packed chunk (u32 LE each), then per chunk its offset, packed length and CRC-32 of its sectors, then the sound coder's starting model (a u32 length, the model deflated), then the chunks: a chunk's packed sectors without their sound, deflated, followed by the sound's stream. Stored, so the player reads one chunk at a time and keeps none of the song (`format/music.h`, `bust_music_song_entry`). The reader also takes `XAC3` (the same entry, its sound coded by the coder's version 3), `XAC2` (a chunk is its packed sectors, deflated) and `XAC1` (the sectors themselves, deflated; also what logical 2048-byte sectors are written as) |
| `audio/music/songNN.flac` | the songs decoded (only with `--music flac`) |
| `content/<path>` | the content root's files |

`<disc path>` is the file under the disc root (`DFS1/G_COMM_E.DFS`, `STAGEE/ST_FRIE.DFS`, `DFS1/ENDING.BPE`); every language's trees are packed (`PLAYER1E..S`, `PLAYER3E..S`, `STAGEE..S`). `.BPE` files are archives like the `.DFS`: the archive layer decodes the byte-pair wrapper. Identical entries share their bytes. The reader also accepts `xa/songNN.raw` / `.iso` (a song's sectors unchunked), `file/XA/DANCEXAn.XA` (the whole files) and FLAC songs.

### Entries the engine does not read

The packer takes every archive whole and the `BIN1` directory whole (`disc_pack.c`). Of the PAL pack's 7899 entries the engine reads all but 340 (`BUST_PACK_LOG` over a battle for each dancer in each language in both costumes, the front end, the Dance View, the endings, the credits and the suite's tests but `disc_setup`; `tools/dev/pack_unused.py`):

| Entries | Count | Raw | Why |
|---|---|---|---|
| entry 3 of every dancer archive (`PLAYER1x`, `PLAYER3x`, costumes A and B) | 280 | 2.15 MB | a `DBI_` blob, the dancer's code overlay (`.claude/docs/decomp/overlays.md`); the engine runs the Lua content instead |
| `DFS1/PRACTI_x.DFS`, whole | 35 | 0.37 MB | no code opens the archive: a picture and a bank of four clips per language |
| entry 0 (the sound bank) of `MODESEL.DFS`, `OPTION.DFS`, `ST_SEL.BPE` | 15 | 0.08 MB | byte-identical copies of `SELECT_E.BPE` entry 0, the one bank the menus load (`main.c` `load_select_sounds`) |
| `BIN1/GAME.DBI`, `SELECT.DBI`, `SELECT2P.DBI` | 3 | 0.06 MB | tables are read from `ADVER.DBI`, `VIEW.DBI` and `ENDING.DBI` only (`extract_ui.c`) |
| `OPTION.DFS` entries 1-3 and 11-13, `DAN_VIEW.DFS` entry 0 | 7 | 0.15 MB | pictures of the original's screens that the engine draws from other entries |

274 of them share their bytes with an entry that is read or with each other (identical entries are stored once), so what only they hold is 0.64 MB raw, 0.44 MB deflated, plus the pictures: about 0.5 MB of a 194 MB pack. A bank is read whole, so a clip no cue names (20 of the 4037 clips, 0.1 MB) is fetched with its bank.

## Sectors, the songs' sound and the movies' frames

A movie and a song are RAW 2352-byte Mode 2 sectors. Three layers make them smaller and give every byte back; `bustpack verify` compares the result with the disc's.

**The packed form of sectors** (`src/pack/cdsector.[ch]`, "CDS1"). Of a sector's 2352 bytes the sync is constant, the address is the sector before's plus one, the subheader's copy is a copy, and the EDC and ECC are sums of the bytes before them: 304 bytes of a Form 1 sector carry nothing. The form keeps a flag byte a sector, the subheaders, the data, and of the rest only what does not come out as the rule gives it. A Form 2 sound sector's 18 sound groups each open with 8 parameter bytes written twice: they are stored once where every copy is one. A form can be read a sector at a time (`bust_cds_read_begin`, `bust_cds_read_sector`), and can be made with the sound of its four-bit sound sectors apart (`bust_cds_pack_sound`): each group's eight live parameter bytes (the group's bytes 4 to 11) and its 112 sound bytes, 2160 bytes a sector, for the coder below. The data of a Form 1 sector after its first 32 bytes can be kept apart the same way (`bust_cds_pack_apart`, `bust_cds_read_video`; 2016 bytes): a movie's video sector is a 32-byte chunk header and that much of its frame's bitstream. `tests/test_cdsector.c` (with the disc: every sector of every movie and XA file comes back).

**The sound coder** (`src/pack/xacodec.[ch]`). XA-ADPCM stores each sample as a 4-bit correction to the prediction of one of four fixed two-tap filters, shifted by the unit's range. DEFLATE leaves a song's sound at 0.73 to 0.79 of its bytes. The coder decodes the samples as it goes and predicts each with two adaptive filters, one after the other:

- **The first** reads eight of the channel's last samples and, under stereo, eight of the other channel's. A pair's left unit is decoded whole before its right one, so for the right channel the left's samples are known past the one being coded: its eight are the left's from four samples later to three earlier (near a unit's end, the last one known repeated). The left channel reads the right's last eight. Normalised step 1/64.
- **The second** predicts the error the first leaves, from the first's last 32 errors and, for the right channel, eight of the left's errors over the same span as above. Normalised step 1/16.
- **The context.** The distance from the format's own prediction to the two filters' sum, in half steps of the unit's range (64 values), and the prediction's recent error against the step (8 values) pick one of 512 adaptive tables of 16 counts, under which a range coder codes the correction; a unit's parameter byte is coded as two nibbles under the channel's last one.
- **Arithmetic.** Inputs are 16-bit; a filter predicts with its weights' upper 16 bits (12 fraction bits, weights within +-8) in 32-bit sums that may wrap, and moves its 32-bit weights (16 fraction bits) by a gain of 14 bits and a shift taken from one 32-bit division, the change rounded. A filter always runs over all its inputs, the absent ones zero, so its loops have a constant length and compile to vector instructions (the file asks GCC for them; Clang makes them at any optimising level). All of it is integer arithmetic on the bytes before, so a decoder follows the encoder on any machine.

The songs' sound comes to about 0.6 of its bytes (nine songs measured apart: 0.56 to 0.62): 133.1 MB for the PAL disc's 40 songs where the deflated chunks took 175.9, and a PAL pack is 194.0 MB.

- **Versions.** The model above is version 4 (`BUST_XAC_VERSION`, entries `XAC4`). Version 3 (entries `XAC3`, the packs made before it: 142.6 MB for the same songs) is the first filter alone with four of the other channel's samples, none of the left's later ones, a step of 1/16 and 64-bit arithmetic; the coder keeps it as a second set of parameters and decodes a stream by its entry's version. What each addition gave, on four songs coded as one stream each: the second filter 3.3 %, the left's later samples 1.5 %, the left's errors in the second filter 0.6 %, the first filter's slower step and the tables' longer memory (a context's counts halved past 12 000, not 6000) 1.1 %.
- **Measured and left out.** Predicting a bar from the bar before it (the songs repeat every 1.7 to 3.8 s; a filter of 8 inputs around the best lag, chosen a sector at a time): 1.6 % with the whole song behind it, 0.3 % within a 64-sector chunk, which holds 3.4 s of a channel. A third filter of 256 errors: 0.6 %. Corrections coded bit by bit under several contexts mixed: 0.1 %. Tables by quarter steps: 0.1 %, less than the larger stored model costs.
- A song is coded in chunks a player can start from, and a model that starts blank costs each 64-sector chunk a third of what the coder saves. The entry therefore holds a starting model for its chunks (`bust_xac_train`: every table's counts, scaled to a total the coder still moves from, and the means of the weights and errors, over one 64-sector stretch of the song in four, each run from a blank model so that the stretches can be trained side by side: within three thousandths of a model trained on the whole song in one run; 25 544 bytes, about 6 KB deflated). Chunks from it take what the song takes as one stream.
- Cost, on a desktop: 85 ns a sample to encode and 91 to decode (version 3: 53 and 58), where a sector is 4032 samples and 53 ms of music: a song decodes at 0.7 % of a core. A song's stretches and chunks are trained and coded on the machine's processors (`format/music.c` `bust_music_song_entry`, `util/pool.h`): 47 s of CPU for the forty songs. The player does not decode in the audio callback: a thread of the song's own (`format/music.c` `ahead_work`) makes the sectors of the chunk being played and then of the next one, each chunk in a slot of its own, and the callback takes finished sectors (`ahead_sector`), waiting only after a jump to a chunk not made yet. Decoded in the callback, a sector at a time, the sound took the audio thread about a millisecond every 53 ms on a phone's cores, and the game's thread lost a frame in forty there (58.4 draws a second where the deflated chunks gave 59.8, at the panel's 60; 60.0 with the thread). The chunk's CRC-32 is checked when its last sector is made.
- Noise costs up to an eighth more than its bytes; the disc's sound is nothing like it. Eight-bit sound sectors and sectors that are not sound stay in the packed form.
- `tests/test_xacodec.c`: sound encoded there from a made-up signal, and random bytes with every parameter value, come back byte for byte from a blank and a trained model, whole and in chunks, mono and stereo; a model's stored form reads back and an unusable one is refused; version 3's streams and trained model are, by their length and CRC-32, the bytes the coder gave when it had that version alone; damaged streams decode within their buffers; a song's entry in a pack gives the same sectors through the player and a damaged chunk is refused; with the disc, one song of every XA file.

**The frame coder** (`src/pack/mdcodec.[ch]`) and a movie's entry (`src/pack/movie.[ch]`, "MOV1"). A version 2 MDEC frame (`.claude/docs/formats/Str.md`) spends ten bits on every block's DC and codes the AC coefficients with one fixed table of (run, level) codes, whatever the picture and the frame before hold; DEFLATE gains nothing on it. The coder reads a frame's codes back into its blocks' quantised coefficients and codes those with an adaptive binary range coder (32-bit range, 12-bit probabilities moved by a 32nd):

- **A block the same as the frame before's** is one decision (21 % of the PAL movies' 7.7 million blocks).
- **The DC** is coded as its distance from a prediction: the median of the left block, the block above and their gradient, or the frame before's DC moved by how that prediction changed, whichever served the two neighbours better.
- **The AC coefficients** go in zig-zag order: after each one whether the block ends, then a position at a time whether it is zero, then the sign and the size (14 unary decisions, then an exponent and its bits). Each decision's probability is kept by position and by what the left block, the block above and the frame before hold at that position.

Integer arithmetic on the frames before, so a decoder follows the encoder on any machine. A frame's bytes come back from its coefficients because its stream is the shortest for them: the table's code wherever it has one, the escape elsewhere, the end code after the last block, zeros to the frame's length. A frame that is not that is refused and its sectors stay in the packed form; bits after the last block that are not the end code and zeros are coded as they are. A movie's whole entry ("MOV1", what packs held before the chunked one) is the packed form with the coded frames' sectors holding their chunk headers alone, then the frames' stream, in the file's order; a file no frame of which is taken is the packed form alone.

**The chunked entry** ("MOV2", `bust_movie_pack_chunks`) is what a pack stores: the same content in chunks of 150 sectors (`BUST_MOVIE_CHUNK`, a second of the movie), for a player that holds three chunks at most and reads the next from the pack as it plays. Little-endian:

| Bytes | What |
|---|---|
| 24 | `MOV2`, then five `u32`: the sectors, the sectors a chunk (the last chunk has what is left), the chunks, the longest chunk's bytes, the longest packed form's bytes |
| 12 a chunk | the index: the chunk's offset from the entry's start, its length, the CRC-32 of its bytes |
| a chunk | three `u32` (the packed form's length, its deflated length, the stream part's length), the chunk's sectors' packed form deflated, the part of the frames' stream |

The frames' stream is one coder's, cut into parts (`bust_mdc_encode_part`: the range coder is flushed and starts over, the model and the frame before stay): a chunk's part holds the frames whose first sector is in the chunk, coded from every frame before, so the chunks are unpacked in order from the first (a movie is played from its start, never sought) and a part costs five bytes beside the whole stream. A frame's later sectors may lie in the next chunk; the unpacker keeps the frame it is giving out across chunks (`bust_movie_stream_next`). A quick pack's chunks hold no part: their forms carry every byte. The entry is stored, not deflated, so a chunk is read from the pack by its place (`bust_pack_stored_range`), and each chunk is checked against its own CRC. `bust_movie_unpack` takes all three forms, so `bustpack verify` and `unpack` and an older pack's entries go on as before.

- Size: the PAL disc's twelve movies are 50.0 MB in a pack where their packed forms deflated were 70.1 (the 62.5 MB of video bitstream comes to 40.3), and a PAL pack is 20.1 MB smaller for it. The chunks cost nothing: 49.94 MB chunked beside 49.95 MB as whole entries deflated, and 70.16 MB beside 70.06 in a quick pack (each chunk's form is deflated on its own).
- Cost, on a desktop: 1.4 ms a frame to encode and 1.2 to decode (a movie plays 15 frames a second: 1.8 % of a core). A pack's movies are packed six at a time on the machine's processors (`disc_pack.c` `add_movies`).
- The player reads a movie as it plays (`ARCHITECTURE.md` "Movies"): `bust_assets_movie_io` gives it the pack's stored entry (or a tree's file) as a source of reads, and `bust_str_open_stream` (`format/str.c`) a thread that reads and unpacks one chunk at a time into three windows of sectors. An older pack's entry, which is deflated, is read whole instead: `bust_assets_read_movie` gives it as stored, `bust_str_open_entry` unpacks the sectors at once with zeros where the coded frames go (the sound's sectors and every header are there: `bust_movie_unpack_begin`, under a millisecond for a 14 MB movie), and a thread of the movie's own fills the frames in order (`bust_movie_fill_next`); `bust_str_next_frame` waits for a frame only when the thread has not reached it. `bustpack verify` and `unpack`, and a read through `bust_assets_read`, unpack the whole entry in one call (`bust_movie_unpack`: 0.4 s a movie, 0.75 s the opening).
- `tests/test_mdcodec.c`: frames built there (table codes, escapes, a repeated frame, another picture size, bits after the last block) come back byte for byte; the refused frames are refused and leave the stream whole; damaged streams decode within their buffers; a movie file built there (frames over several sectors with sound sectors between, a refused frame, a sum off by a bit) comes back byte for byte, with and without the sums; with the disc, every movie comes back byte for byte and a reader over the entry gives the file's frames and sound. The chunked entry of the built movie, at 1, 2, 4, 7 and 150 sectors a chunk, with the coder and without: byte for byte whole and a chunk at a time, a chunk out of its turn or with a bit off refused, 200 damaged copies each refused or unharmed; a reader that takes it as it plays, from the chunks and from the raw sectors, gives the frames and (pulled as the frames go) the sound of the reader over the sectors in memory; with the disc, the same for every movie, coded and quick, and the chunked entries within a hundredth of the whole ones' size.

## The pack file (`.bustpak`, `src/pack/pack.[ch]`)

Building a PAL pack from a disc tree takes 9.2 s on a desktop of eight cores and sixteen threads (78 s of CPU), 10.7 s on eight of its threads, 16.8 s on four, 31 s on two and 59 s on one; its memory peaks at about 230 MB whatever the cores. The archives are made 32 at a time on the machine's processors (`disc_pack.c` `pack_archives`: a job reads its own archive's entries and encodes what needs it, and a batch's entries then go to the writer in order), where one thread took 3.3 s for them. The songs' coder is 47 s of that CPU and the movies' 6. The quick pack (`--quick`, the window's QUICKER SETUP: the songs as "XAC2" entries, the movies as packed forms, both deflated) takes 2.9 s there, 5.9 s on four cores, 10 s on two and 19 s on one, with a peak of 260 MB; an engine reads either. The writer takes its entries in batches (32 MB of data or 1024 entries) and compresses and sums a batch on the machine's processors, then writes it in the order given (`writer_flush`); an input of 2 MB or more is deflated in parts of 1 MB side by side, joined into one stream by an empty stored block after each part but the last (`deflate.c` `PART`). The parts and the batches do not depend on the machine, so a pack's bytes do not. On a 2018 handheld (two Cortex-A72 and four A53, the tree on its flash) it takes 51 s (3 min 52 s of CPU), where the songs' version 3 took 39 s (2 min 43 s), and the quick pack 22.5 s; `bustpack verify` there, on one thread, 2 min 8 s. Its forty songs are the same bytes as a desktop's.

One file, little-endian, deterministic: the same disc always packs to the same bytes (sorted names, no timestamps).

```
header (32 bytes)
	u8[8]  magic "BUSTPAK1"
	u32    version (1)
	u32    flags (bit 0: the table of contents is deflated)
	u64    toc_offset
	u32    toc_size   (as stored)
	u32    toc_crc32  (of the table itself)
entry data, each 8-byte aligned
table of contents (at toc_offset; deflated: its u32 length, then its DEFLATE stream)
	u32    entry count
	per entry, sorted by name (bytewise):
	u16    name_length
	u8[]   name  (UTF-8, '/' separated, no leading slash)
	u8     kind   (1 png, 2 flac, 3 data)
	u8     codec  (0 stored, 1 deflate)
	u16    reserved (0)
	u64    offset
	u64    packed_size
	u64    raw_size
	u32    crc32 of the raw bytes
```

The writer deflates the table (the PAL pack's 529 KB of names and offsets come to 79 KB); a pack from before that has it as it is and no flag, and the reader takes both (`tests/test_pack.c`). PNG and FLAC entries are already compressed and stored as they are; `data` entries are deflated unless noted. The reader keeps only the table in memory and fetches an entry (seek, read, inflate, CRC check) when asked; the writer streams, so a pack needs only the memory of its largest entry. A pack is opened with `bust_pack_open(path)` or `bust_pack_open_io` (a caller-supplied `read_at`, for a memory map); assets are fetched by name with `bust_pack_get`. Reads are thread-safe (`pread` on POSIX, a lock around seek and read elsewhere); `bust_pack_prefetch` reads entries ahead for the round loader (`.claude/docs/engine/ARCHITECTURE.md` "Loading"). `--pack FILE` or `$BUST_PACK` selects the pack.

With both `--disc DIR` and `--pack FILE`, `bust_assets_open_both` looks every plain file and archive up in the unpacked tree first and in the pack only when the tree does not have it; the music tries the tree's RAW XA files before the pack's songs. A pack alone and a tree alone each work.

The content scripts: with no unpacked content of the current `BUST_CONTENT_VERSION`, `bust_content_ensure` writes the pack's `content/` entries out (when their `version.bdat` matches) before trying the disc, so a pack alone starts. A pack alone whose content is another version's (a pack made by an older or newer engine) has its own content written out whole, under its own version, and the log says `the game data pack holds content of version N and this engine's is M ... import or pack the game data again`: the extractors read the disc's archives as they were (the TIM headers, the overlays inside the DFS files), which a pack does not hold, so the content cannot be remade from a pack (it would lack the floors and the rigs).

**The game data's check** (`script/content.c` `data_check`, run by `bust_content_ensure`; `bust_content_data_problems`): once the content is in place the pack and the content root are looked over, and each thing that is not as this engine expects is a line of the log under the fixed prefix `DATA PROBLEM:`, between two banner lines:

- the pack holds no content scripts, or its content is another version's (an older or a newer engine made it);
- the pack holds entries outside the families this engine reads (`arc/`, `content/`, `file/`, `xa/`, an older pack's `audio/`): another layout;
- a pack alone holds fewer than the 40 songs as `xa/songNN.xac`: an older layout, or a pack cut short;
- the content root, or the language's, is not this engine's version;
- a dancer's content file has no `[rig:` section or a stage's no `[floor` section (the indexes `dancers.bdat` and `stages.bdat` aside): the content is not whole.

The game goes on, and says so on the screen once (GAME DATA PROBLEM / MADE FOR ANOTHER VERSION, OR NOT WHOLE / PACK OR IMPORT THE GAME DATA AGAIN). `bust_a_groove --check-data --disc DIR` or `--pack FILE` runs the check alone, opens no window and exits 1 when there is a problem. `BUST_STRICT_DATA=1` in the environment stops a run at the start with exit status 3 instead of going on: automation and a device's measurements set it, since a wrong picture is not seen from a log (`tests/test_data_check.c`).

## The tool

`bustpack` is built by `make` with the game, or alone by `make pack` (no dependencies; it links the engine's `format/`, `pack/` and `script/` sources, so it runs the content extractor, the legacy readers and the overlay emulator).

```
bustpack pack    --disc <disc tree, .cue, .bin or .iso> --out game.bustpak [--music flac] [--quick]
bustpack extract <.cue, .bin or .iso> --out <dir>               # the disc tree (.claude/docs/formats/DiscImage.md)
bustpack list    game.bustpak
bustpack unpack  game.bustpak --out <dir>                       # PNG, FLAC, text, raw: viewable with any tool
bustpack verify  game.bustpak --disc <disc>                     # re-derives every asset from the disc and compares
bustpack icons   [--disc DIR | game.bustpak] --out OUTDIR       # the application icons (below)
bustpack bundle  --release <download> (--disc <disc> | --pack <file>) --out <file>   # "Prepared packages"
```

An image given as `--disc` is extracted to a tree beside the output, and only the files the extraction wrote are removed afterwards.

`verify` is the proof of "lossless": it decodes each asset from the disc with the legacy readers, decodes the same asset from the pack with the engine's readers, and compares bit for bit (the songs' sectors, the plain files, every archive entry).

## Verification

- Each reader has a test against known vectors (`tests/test_pack.c`: inflate against zlib streams, PNG and FLAC round trips, the pack against hand-built files; the vectors are made by `tests/gen_pack_vectors.py`) and `tools/pack/xcheck.py` reads the engine's encoders' output with zlib, PIL and ffmpeg and theirs with the engine's readers.
- `bustpack verify` over the real disc is the integration test of the whole pipeline.
- **Pack-only equals disc:** with a pack built from the `.cue` and no disc tree, the headless `--battle` frame on every stage and the front end's frames are byte-identical to the disc tree's, the content scripts it writes equal the disc-extracted ones, and the suite passes. The oracle tests (the frozen battle RAM, the EXE tables) run against the pack-backed engine; a test that fails after a format change is a conversion bug.
- A pack holds a texture's TIM place in its index, which the stage's TIM list (`model/stage.c`: its pixel mode) and the panorama's image/CLUT pairing (`app/battle_setup.c` `tim_rect`) read (`bust_archive_tim_place`); `disc_params.c` reads a stage overlay's entry 0 through `bust_archive_raw`.

## Application icons

`bustpack icons [--disc DIR | game.bustpak] --out OUTDIR` (`engine/src/app/icons.[ch]`) writes the port's icons from the user's own disc. Made from the disc they are game content: write them outside the repository (the scratch directory, `proprietary/`, `engine/build/`).

The running program's windows carry an icon of their own (`main.c` `window_icon`, `icons.c` `bust_icon_window`, `platform/sdl.c` `bust_platform_set_icon`, kept for every window the renderers make): the engine's own icon until game data is open (the disc window too), then the save's icon at 64 px by whole pixels on clear. It is made at run time from the player's data, nothing written. On Wayland SDL hands it over through `xdg-toplevel-icon-v1` where the compositor offers it. `tests/test_icons.c` checks both.

| file | size | source |
|---|---|---|
| `steam/icon_small_{16,32,64}.png` | 16 / 32 / 64 | the memory card save's icon (`.claude/docs/formats/SaveIcon.md`), by whole pixels, its clear pixels clear (frame 0 of the edition's header: NTSC-U's has three frames, `bust_icon_save_frame`) |
| `steam/icon_{32,184,256}.png` | 32 / 184 / 256 | the logo, 92% of the width, on black |
| `steam/page_background.png`, `steam/header_capsule.png` | 1438 x 810, 920 x 430 | the title picture whole (fitted, black bars: no crop), not made without the disc |

Without the disc (or a pack) each image is the engine's own icon, the one of `packaging/linux/io.github.Keyaku.OpenGroove.svg` drawn by `icons.c` (`app_icon`; a change to the SVG is made there too): the rounded plate on clear, the whole square for iOS, and for Android's adaptive icon the record alone over `res/drawable/ic_launcher_background.xml`. `ports/android/build.sh` and `ports/ios/build.sh` make this tree anew at each build unless `ICONS` names another.

The logo is HIRO's stage texture `STAGEE/ST_HIRO.DFS` entry 4 in palette row 4, its bottom-left quarter: the logo on black, lit pixels x 2..125, y 179..202 (read from the lit-pixel bounds); the icons take (0, 177, 128 x 28), bilinear when enlarged. It is small (124 x 24 lit). The 1P select's right curtain with the logo is `DFS1/SELECT_E.BPE` entry 6 (216 x 228, 8bpp, one palette row: `frontend_draw.c` `sel_right`), on its curtain, not on black. The whole title picture (`DFS1/TITLE.DFS` 0 and 1) is the Steam background and header capsule only, not the logo.
