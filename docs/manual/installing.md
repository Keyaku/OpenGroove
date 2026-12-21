# Installing

Every release carries the engine alone, ready to take a disc image; the game's data comes from the player's disc on the first start. The downloads are on the project's [releases page](https://github.com/Keyaku/OpenGroove/releases/latest).

## Per system

| System | Download | Steps |
|---|---|---|
| Linux (x86-64) | `OpenGroove-<version>-linux-x86_64.tar.gz` | Unpack anywhere and run `bin/bust_a_groove`. It carries its own SDL3. |
| Linux, Flatpak | `OpenGroove-<version>-linux-x86_64.flatpak` | `flatpak install --user OpenGroove-<version>-linux-x86_64.flatpak`, then start it from the application menu. Needs Flathub for its runtime. |
| Steam Deck | either Linux download | Add `bin/bust_a_groove` (or the Flatpak) to Steam as a non-Steam game. |
| Windows (x86-64) | `OpenGroove-<version>-windows-x86_64.zip` | Unpack and run `bin\bust_a_groove.exe`. |
| macOS (Apple silicon or Intel) | `OpenGroove-<version>-macos-arm64.zip` or `-macos-x86_64.zip` | Unpack and move `OpenGroove.app` to Applications. |
| Android 5.0 or later | `OpenGroove-<version>-android.apk` | Install it directly, or add OpenGroove to [Obtainium](https://obtainium.imranr.dev/) to get its updates. |
| iOS 11 or later | `OpenGroove-<version>-ios.ipa` | Install it with AltStore Classic or SideStore, which sign it with your Apple ID (with a free account the app must be refreshed every 7 days), or with TrollStore on the iOS versions it supports. In AltStore or SideStore, adding the source `https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json` (Browse, Sources, +) lists OpenGroove there and offers each new release as an update. AltStore PAL cannot install it: that store only carries apps notarised by Apple. |

## Unsigned builds

Signing for Windows, macOS and iOS needs paid certificates, which the project does not have.

- **Windows:** SmartScreen warns on the first start. Choose *More info*, then *Run anyway*.
- **macOS:** the first start is refused, since the app is not notarised. Open *System Settings > Privacy & Security* and choose *Open Anyway* under the message about OpenGroove, or run `xattr -dr com.apple.quarantine /Applications/OpenGroove.app` once.
- **iOS:** the sideloading tool signs the app on install.

## The first start

| System | What to do |
|---|---|
| Desktop | A small window asks for the disc. Drop its `.cue` (or `.bin`) on it or press *Browse...*. The list at the top right picks the language. The game is imported once, in about a minute, then starts. |
| Android | The system's file picker opens: pick the disc's `.bin` (not the `.cue`, since the picker hands over one file). A pack made on a computer is taken too. |
| iOS | Import the disc once with the desktop version, then copy the pack it makes (`packs/` in its data folder, below) into OpenGroove's folder with the Files app. |

The import asks nothing but the disc: the game takes the system's language (OPTIONS > SYSTEM > LANGUAGE changes it) and makes a pack of about 205 MB, in under a minute on a recent phone. Each edition is imported the same way; OPTIONS > SYSTEM > GAME DATA switches between them. A disc can also be named on the command line: `bust_a_groove "/path/to/Bust a Groove.cue"`. [Running](running.md) has the command line and the packs in full.

## Where things are kept

| System | Settings and saves | Imported packs |
|---|---|---|
| Linux, macOS | `~/.config/bust_a_groove/` | `~/.local/share/bust_a_groove/packs/` |
| Flatpak | `~/.var/app/io.github.Keyaku.OpenGroove/config/bust_a_groove/` | `~/.var/app/io.github.Keyaku.OpenGroove/data/bust_a_groove/packs/` |
| Windows | `%APPDATA%\bust_a_groove\` | `%USERPROFILE%\.local\share\bust_a_groove\packs\` |
| Android | the app's internal storage | `Android/data/io.opengroove.engine/files/packs/` (also read: `Android/obb/io.opengroove.engine/` and a folder you choose) |
| iOS | the app's own storage | the app's Documents and its `packs` folder |

Every run keeps its log, to attach to a problem report: `last_run.log` in `~/.local/state/bust_a_groove/` on Linux (`~/.var/app/io.github.Keyaku.OpenGroove/.local/state/bust_a_groove/` for the Flatpak), `log.txt` in `Android/data/io.opengroove.engine/files/` on Android and in the app's folder in Files on iOS. It is written over at each start and holds at most 1 MB ([Running](running.md)).

The `XDG_CONFIG_HOME`, `XDG_DATA_HOME` and `XDG_STATE_HOME` variables move them on every desktop system. `bust_a_groove --version` prints the version to quote in a report.

## Ready-to-play packages

`bustpack bundle` turns a release download and your disc into one package for that system that installs the game with its data, so another computer or a phone needs no import of its own. The package holds the game's data made from your disc: it is for your own devices and is never shared or published. The releases themselves carry the engine alone.

```sh
bustpack bundle --release OpenGroove-<version>-<system>.<ext> --disc "Bust a Groove.cue" --out <package>
```

`--pack FILE` takes a pack already made instead of the disc, and `--quick` makes the quicker, larger kind. The system is the download's.

| System | Package | What opening it does |
|---|---|---|
| Linux | a self-installing `.run` (from the `.tar.gz`) | Installs the program into `~/.local/share/OpenGroove/`, the game's data where the game reads it, and an application menu entry (with an Uninstall action), then starts the game. Mark it executable if your file manager asks. |
| Windows | a self-installing `.exe` (from the `.zip`) | Asks first, then installs into `%LOCALAPPDATA%\Programs\OpenGroove\` for the current user (no administrator rights), adds a Start menu shortcut and an entry under *Settings > Apps* to uninstall it, and starts the game. Unsigned: SmartScreen warns as above. |
| macOS | `OpenGroove.app` with the data inside (a `.zip`, from the `.zip`) | Move it to Applications. The first start copies the data to where the game reads it. Open it as an unsigned build (above); if macOS calls it damaged, run `codesign --force --deep -s - /Applications/OpenGroove.app` once. |
| Android | an `.apk` with the data inside (from the `.apk`) | Install it. The first start copies the data to the game's packs folder, showing the progress, and starts again on it. |
| iOS | an `.ipa` with the data inside (from the `.ipa`) | Sideload it as above. The first start copies the data into the app's Documents. |

An Android package must be signed again, since any change to an APK voids its signature: give your key with `--keystore FILE --ks-alias NAME` (`--ks-pass` and `--key-pass` take `pass:...`, `env:VAR` or `file:PATH`; without them you are asked). It needs `ANDROID_HOME` set to an Android SDK with its build-tools. Signed with a key other than the release's, the package cannot be installed over the release (uninstall that first), and later releases will not install over it.

The copied data stays where the plain game reads it, so updating with an ordinary release later keeps it. On a phone or a Mac the package's own copy stays inside the app, about 210 MB more. The Linux and Windows installers write their own uninstaller; it removes the program, its menu entries and the data it installed, and keeps settings and saves. The Linux and Windows installers are built by `make setup` (the Windows one with a MinGW-w64 cross compiler), beside `bustpack`.
