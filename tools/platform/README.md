# Platforms

`tools/platform/run.sh PLATFORM` builds the game for a platform and launches it there; with no platform named it takes the default one, `native`. What that means for each platform is a file of shell functions:

| File | What |
|------|------|
| `PLATFORM.sh` | the shared part: how the platform is built and launched, with no path of anyone's computer |
| `local/PLATFORM.sh` | this computer's part (git-ignored), read after the shared one: it sets its variables or defines its functions anew |

Either file alone makes a platform. `tools/platform/run.sh -l` lists them; one that has no `platform_run` is "not set up".

The default is another one with a line in `local/run.sh`: `DEFAULT_PLATFORM=psp`, or `DEFAULT_PLATFORM="android emulator"` for a platform that takes a target.

## What a file defines

- `platform_run [TARGET...] [-- ENGINE ARGS...]` launches the game. Required.
- `platform_build [TARGET...]` makes the build. Without it the launcher goes straight to the launch.

`$ROOT` (the repository), `$ENGINE` (`engine/`), `die MESSAGE`, `has COMMAND` and `platform_split "$@"` (sets `TARGET` and `ENGINE_ARGS`) are there for both.

## Platforms with a shared file

| Platform | Variables and functions for the local file |
|----------|--------------------------------------------|
| `native` | `NATIVE_DISC`: the disc to open (default: the one the game remembers) |
| `flatpak` | `FLATPAK_BRANCH`: the branch it is installed as (default `master`); `FLATPAK_DISC`: the disc to open |
| `android emulator [AVD]` | `ANDROID_AVD`: the AVD when none is named; `ANDROID_PACK`: the pack copied to an emulator that has no game data; `ANDROID_EMULATOR_ARGS`: more options for the emulator |
| `android device [SERIAL]` | `ANDROID_SERIAL`: the device when none is named (else it asks) |
| `psp` | `psp_emulator FILE`: the command that runs the emulator (default `PPSSPPSDL`); `PSP_PACK`: the pack (`bustpack pack --quick`) for a build that has none |

## Setting up another platform

Windows on Linux, for example, is one local file with whatever Wine the computer has, `local/windows.sh`:

```sh
platform_build() { my-windows-build; }

platform_run() {
	[ "${1:-}" != -- ] || shift
	wine "$ENGINE/build/windows/bust_a_groove.exe" "$@"
}
```
