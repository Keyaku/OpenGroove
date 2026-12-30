# OpenGroove engine manual

OpenGroove is an engine for Bust a Groove (PlayStation, 1998). It reads the game's data from the player's own disc and runs it on current systems: the desktop (Linux, Windows, macOS), Android and iOS, with an OpenGL or a Vulkan renderer, and through a platform layer on other hardware (a PSP build is in progress).

This manual describes the engine: how to build and run it, how it is organised, how its content and scripts work, and how to extend it with mods. It describes the engine as it is now.

The research behind the engine (how the original game works, its file formats, its code at the original's addresses, and the measurements each port was checked against) is in [`.claude/docs/`](../../.claude/docs/README.md). The manual cites it where a detail rests on the original's behaviour.

## Pages

| Page | What it covers |
|---|---|
| [Overview](overview.md) | What the engine does, the repository's parts, the concepts the other pages use. |
| [Installing](installing.md) | The downloads per system, unsigned builds, the first start, where the files are kept, ready-to-play packages. |
| [Building](building.md) | Dependencies, the make and CMake builds, release builds, cross-compiling. |
| [Running](running.md) | Discs and images, the first run, the command line, settings and presets, packs, environment variables. |
| [Architecture](architecture.md) | The module map, the boot, the main loop and its ticks, the data flow from the disc to the screen, threading, memory, budgets. |
| [Rendering](rendering.md) | The renderer interface and its back ends, a frame's parts, depth and ordering, the projection, lighting, graphics settings, shader effects. |
| [Shaders](shaders.md) | Writing a shader effect: the file, the stages, what the engine gives them, the library, parameters, needed settings, Vulkan, reloading. |
| [Content](content.md) | The content root and its layers, the `.bdat` grammar, the extractor, the registries, stages, dancers, rules, menus, languages. |
| [Scripting](scripting.md) | The Lua runtime, the behaviour host and its hooks, the `ctx`, retained sets, the API by table, the profiler, a worked example. |
| [Modding](modding.md) | What a mod is and can bring, the example mod, checking and packing a mod, the rules a mod follows. |
| [Testing](testing.md) | The test suite and its oracles, headless runs, frame shots as data, automation, tracing, the debug console, the CI checks. |
| [Platforms](platforms.md) | The desktop, Android and iOS, controllers and touch, what differs per platform. |
| [Porting](porting.md) | The platform layer: a port's folder, the questions it answers, drawing on a chip without shaders, adding a machine. |
| [PSP](psp.md) | Building and running the PSP port, its processor clocks, how it uses the hardware, possible improvements. |
| [RetroAchievements](retroachievements.md) | The site's achievements on the player's account: the login, the page, which discs and systems, the runs that earn nothing. |
| [Netplay](netplay.md) | Two devices in one versus round: Bluetooth, the local network, the internet, the rendezvous server, how the devices stay together. |
