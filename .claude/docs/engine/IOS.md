# iOS

The engine as an iOS app (`.ipa`), built on Linux with no Mac and no Xcode. The C sources are the desktop SDL build's; SDL3 (static) provides the UIKit app, window, audio and controllers.

## Requirements

- LLVM: `clang`, `ld64.lld`, `llvm-ar`, `llvm-ranlib`; `cmake`, `ninja`, `curl`, `zip`.
- An iPhoneOS SDK: `IOS_SDK=<dir>.sdk`, else `ports/ios/build.sh` fetches theos's `iPhoneOS16.5.sdk` (a redistribution of Apple's headers and `.tbd` stubs; github.com/theos/sdks) into `build/ios-deps/sdk/` once.
- SDL3's source tree, fetched once into `build/ios-deps/SDL3-<version>/` (`SDL_VERSION`, default 3.4.18).
- Device: iOS 11.0 (SDL3's oldest) or later (`IOS_MIN`), arm64, OpenGL ES 3.0 (A7 and later).

## Use

```
ports/ios/build.sh                                       # build/ios/OpenGroove.ipa
build/bustpack pack --disc "<dump>.cue" --out game.bustpak   # the game data (~290 MB), the user's own disc
```

The `.ipa` is ad-hoc signed. It installs through TrollStore (permanent) or a sideloading tool such as SideStore or AltStore with a free Apple ID (the app then expires after 7 days). `game.bustpak` is copied into the app's folder (Files, On My iPhone, OpenGroove). The release workflow's `ios` job builds the same `.ipa` on Ubuntu's LLVM (`VERSION` the tag's numbers) and attaches it as `OpenGroove-<tag>-ios.ipa`, with `altstore-source.json` beside it (`.github/scripts/altstore_source.py`: an AltStore / SideStore source listing that `.ipa`, its version the tag's numbers, its size, iOS 11 at least), so `releases/latest/download/altstore-source.json` always lists the latest release.

## Files

| Path | What |
|------|------|
| `ports/ios/build.sh` | the build: SDK and SDL fetch, CMake + Ninja with `toolchain.cmake`, the bundle by hand (`Payload/OpenGroove.app`: executable, `Info.plist`, `PkgInfo`, `scripts/`, icons), zipped as `build/ios/OpenGroove.ipa` |
| `ports/ios/toolchain.cmake` | `CMAKE_SYSTEM_NAME iOS`, arm64, clang with `--target=arm64-apple-ios<IOS_MIN>`, `CMAKE_LINKER_TYPE LLD`, `CMAKE_OSX_SYSROOT=$IOS_SDK` |
| `ports/ios/CMakeLists.txt` | the executable `OpenGroove` (all of `src/`, plus `availability.m`), Lua, SDL3's static library (`SDL_VULKAN` with `BUST_IOS_VULKAN`: "Vulkan (MoltenVK)"); defines `BUST_GLES` and `BUST_CONSOLE_SOCKET` (the control socket, `debugd.c`'s socket part only); links with `-adhoc_codesign -dead_strip` |
| `ports/ios/availability.m` | `__isPlatformVersionAtLeast` / `__isOSVersionAtLeast`, which `@available` in SDL's Objective-C calls: Apple's clang takes them from compiler-rt's `libclang_rt.ios.a`, which a Linux LLVM does not ship; here they come from `NSProcessInfo.operatingSystemVersion` |
| `ports/ios/Info.plist.in` | `NSBluetoothAlwaysUsageDescription` and `NSLocalNetworkUsageDescription` for netplay (`NETPLAY.md` "Bluetooth": iOS asks when the NETWORK screen first opens); bundle id `io.opengroove.engine`, landscape and portrait (`CONTROLLERS.md` "The layout editor"), status bar hidden, `UILaunchScreen` (full screen, no storyboard), `UIFileSharingEnabled` + `LSSupportsOpeningDocumentsInPlace` (the Documents folder in the Files app), `UIApplicationSupportsIndirectInputEvents` (pointer input), `GCSupportedGameControllers` ExtendedGamepad, `NSBluetoothAlwaysUsageDescription` (SDL's HIDAPI over CoreBluetooth) |
| `src/platform/ios.c` | `SDL_main`: the storage set-up, then the engine's `main` (renamed `bust_engine_main` in `app/main.c`) on the main thread |

## Runtime paths (`src/platform/ios.c`)

| Variable | Value |
|----------|-------|
| `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_STATE_HOME` | `$HOME/Library/Application Support/{config,data,state}`: settings and save slots (not shown in Files) |
| `BUST_DISC` | `Documents/disc` when it is a directory (an unpacked tree) |
| `BUST_PACKS_DIR`, `BUST_PACKS_EXTRA` | `Documents/packs` (made at the start, so the Files app shows it) and `Documents`: the packs' folders (`DISTRIBUTION.md` "The packs' folders"). The start-up names no pack: the game plays the one remembered, else the one the scan picks among `*.bustpak`, `*.obb` and `game.pack` there. GAME DATA's table chooses another; iOS starts no program, so the game remembers the pack and closes (`SETTINGS.md` "GAME DATA"). Inferred: this path is built for iOS and checked on the desktop's tests only, not run on a device |
| `BUST_SCRIPTS` | `Library/Application Support/scripts` (the content: from the pack, else extracted from the disc on the first run) |
| `BUST_ENGINE_SCRIPTS` | `<bundle>/scripts`, read in place (`SDL_GetBasePath()`) |
| stderr / stdout | development build: `Documents/log.txt` / `stdout.txt` (visible in Files); `RELEASE=1 ports/ios/build.sh` (`BUST_RELEASE`: no debug tools): the engine's messages alone in `Documents/log.txt` (`bust_log_to_file`, at most 1 MB a run), stderr and stdout on the device's console |
| working directory | `Documents/` |

Variables already set are not overridden. Debug environment: `Documents/env.txt` holds `KEY=VALUE` lines (`#` comments) that override the environment, as on Android (`BUST_AUTO`, `BUST_TIMING_LOG`, `BUST_TRACE`, `BUST_BATTLE`, `BUST_RENDERER`, `BUST_CONSOLE`, ...). The app takes no command line, so `env.txt` is how it is configured.

SDL hints set by the port: not `SDL_HINT_JOYSTICK_HIDAPI_STEAM` (set elsewhere: on iOS SDL's Steam Controller support starts CoreBluetooth, and iOS then asks to turn Bluetooth on over every start while it is off; a DualShock 4 and the other pads the system supports come through the GameController framework), `SDL_HINT_AUDIO_CATEGORY` `playback` (the music plays with the silent switch on), `SDL_HINT_ORIENTATIONS` the landscapes, or portrait under IOS SETTINGS > ORIENTATION (`CONTROLLERS.md` "The layout editor"; `BUST_ORIENTATIONS` in `env.txt` names SDL's own list, for a test).

## The debug console

`BUST_CONSOLE=7777` in `env.txt` opens the control socket as a TCP listener on the device's `127.0.0.1:7777` (loopback only; `.claude/docs/engine/TESTING.md`). Every console command works (`state`, `lua 6*7`, `hud off`, ...), which makes it the way to drive the app.

## Platform differences in the C code

- `ports/ios/src/ios_machine.h`: iOS's answers to the general code's questions (`src/util/machine.h`, `ARCHITECTURE.md` "A machine's port"), named by the build as `BUST_MACHINE_H`: a phone (`BUST_MACHINE_PHONE` 2), one window, a keyboard on the screen, packs only, a main of its own. Apple's own interface (UIKit's framebuffer, the app's container, the background rule) is called under `TARGET_OS_IPHONE`.
- `src/platform/sdl.c`: a machine of one window (`BUST_MACHINE_ONE_WINDOW`, as Android), so every window is `SDL_WINDOW_FULLSCREEN` (the window settings do not apply; the output is DEVICE), and under `TARGET_OS_IPHONE` also `SDL_WINDOW_HIGH_PIXEL_DENSITY`, so the drawable is the screen's pixels and not its points; `picture_rect`'s `px_ratio` maps the events' points. There is no `SDL_StartTextInput` (it would raise the on-screen keyboard).
- GL framebuffer: a UIKit view's GL target is a framebuffer object of its own, not 0. `bust_platform_present_gl` reads `SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER` and hands it to `bust_gl_set_window_framebuffer` (`gfx_gl.c`), which `bust_gl_present` binds (0 everywhere else).
- GL present: SDL's `swapBuffers` (`SDL_uikitopenglview.m`) presents the renderbuffer bound at the swap, and `gfx_gl.c` `make_target` leaves its depth renderbuffer bound, so `bust_gl_present` binds the view's colour renderbuffer (`SDL_PROP_WINDOW_UIKIT_OPENGL_RENDERBUFFER_NUMBER`) after its draw. Without it the screen stays black.
- GL invalidation: Apple's OpenGL ES 3.0 on Metal raises `GL_INVALID_ENUM` for `glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, { GL_DEPTH_STENCIL_ATTACHMENT })` (the ES 3.0 spec allows it, and desktop Mesa accepts it). The depth and stencil attachments are named separately.
- GL diagnostics: every GL start logs `gl: <version>, <renderer>` (for example `OpenGL ES 3.0 Metal - 94.5, Apple A<n> GPU`) and, once, `gl: first present: window framebuffer N (bound N), renderbuffer N, status, error, sizes` (desktop: 0, 0, 0, status 0x8cd5 complete, error 0). `gl: error 0x... after <stage>` is logged for any GL error found after the context's creation, the programs, the vertex layout, the atlas, the render target, the frame's uploads and its batches (`gfx_gl.c` `gl_errors_after`).
- Background: iOS ends an app that issues GL commands in the background. On `SDL_EVENT_DID_ENTER_BACKGROUND` the event pump holds (audio paused, `SDL_WaitEventTimeout`) until `WILL_ENTER_FOREGROUND` / `DID_ENTER_FOREGROUND`, then resets the frame clock. `SDL_EVENT_TERMINATING` quits (all platforms).
- The software frame is presented through SDL's renderer (Metal on iOS); `BUST_PRESENT_GL` keeps its desktop default (off).
- Stack: iOS gives the main thread 1 MiB and other threads 512 KiB. The engine runs on the main thread with no extra thread (unlike Android): the desktop build under `ulimit -s 512` (glibc's thread stacks follow the limit, so the software renderer's workers and the round loader are tested at 512 KiB too) runs `scripts/auto/tour.lua` and a GL battle (`round_reset.lua`) to `auto: ok` from a fresh content extraction.

## Build facts

- SDL 3.4.18 configures and builds for iOS on Linux with this toolchain (video uikit, render metal + ogl_es2, audio coreaudio, joystick hidapi + mfi). The only missing link symbol is `__isPlatformVersionAtLeast` (118 references from SDL's `.m` files); `availability.m` supplies it.
- `ld64.lld` writes an ad-hoc `LC_CODE_SIGNATURE` only with `-adhoc_codesign` for an iOS target (none by default). The executable carries `LC_VERSION_MIN_IPHONEOS` 11.0, sdk 16.4 (the 16.5 SDK's stubs say 16.4; from a 12.0 target the linker writes `LC_BUILD_VERSION` instead); the frameworks linked are SDL's (CoreHaptics weak).
- The desktop tour's peak RSS is 130 MiB; the pack alone (`--pack`, no disc) runs the tour (`auto: ok`).

## Performance

A battle draws about 50 frames a second on an A-series phone under both OpenGL ES 3.0 and the software rasteriser: the PAL game rate, not a renderer or vsync limit, since `loop_pace` skips a redraw when no game frame passed and no event is pending (the draw rate rises to the render rate during auto-play, `bust_auto_active`, or a stream of events). The software rasteriser costs about four to five times OpenGL's CPU time and stays inside the 20 ms budget. RENDER RESOLUTION offers MATCH, MATCH 2X and MATCH 3X; each holds 60 draws a second under OpenGL ES 3.0 on such a phone. `BUST_TIMING_LOG` gives the figures (`log.txt`).

## Vulkan (MoltenVK)

A build carries the Vulkan renderer (`ports/ios/build.sh`, `VULKAN=1` by default; `VULKAN=0` leaves it out) through MoltenVK, the Khronos Group's Vulkan on Metal (Apache 2.0), the engine's one third-party library on iOS beside SDL3 and Lua: its release for iOS (`MOLTENVK_VERSION`, 1.4.2) is fetched into `build/ios-deps` once and checked against its SHA-256, its headers build the engine's back end (`BUST_IOS_VULKAN` in `ports/ios/CMakeLists.txt`: `BUST_VULKAN`, SDL's `SDL_VULKAN`), and its framework goes into the bundle with its licence (`Frameworks/MoltenVK.framework`, 4.8 MB). `platform/sdl.c` `vulkan_library` names it to SDL before a Vulkan window is made. The back end is `gfx_vk.c` unchanged (`VULKAN.md`): MoltenVK 1.4.2 offers the Vulkan 1.3 the back end asks for, dynamic rendering, the dynamic depth and stencil state and the fragment's demotion included.

SYSTEM > RENDERER lists OPENGL and VULKAN; OpenGL is the default on iOS (`bust_settings_renderer`: Android's is Vulkan), since Vulkan through MoltenVK takes about a third more memory (graphics memory most of it). MoltenVK 1.4.2 needs iOS 15: on an older iOS, or in a bundle without the framework, Vulkan does not start and the run goes on with OpenGL, as anywhere. MoltenVK reports one warning (`bufferDeviceAddress`, which the back end does not use).
