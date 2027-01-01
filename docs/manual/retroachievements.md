# RetroAchievements

The engine can earn the achievements that [RetroAchievements](https://retroachievements.org) keeps for Bust a Groove, on the player's own account there. The site's set is written for the console's memory; the engine serves the values the set reads at the console's addresses, from its own state, and RetroAchievements' client library (rcheevos) judges the set against them each frame of the game.

The evidence (the memory the set reads and how each value is served, the requests, the tests) is in [`.claude/docs/engine/RETROACHIEVEMENTS.md`](../../.claude/docs/engine/RETROACHIEVEMENTS.md).

## Status

| | |
|---|---|
| Disc | The American disc (`SCUS_942.63`) has a set. RetroAchievements knows no set for the European or the Japanese disc: logged in with one of them, the page says the disc has no achievements and nothing is earned. |
| Mode | Casual (softcore) only. Hardcore asks for guarantees a port's settings do not give, so the engine never asks for it. |
| Systems | Linux, Android, Windows, macOS and iOS, each through the system's own HTTPS client. The macOS and iOS ones have not been tried on a device. |
| Checked | Linux and Android against the real site: the login, the kept login, the set loaded and listed, a refused password. The Windows client is compiled and never run. |
| Emulator | The site lists clients it knows. Until it knows this engine, its answer carries a warning entry, which the page leaves out. |

## Logging in

EXTRA > RETROACHIEVEMENTS is the page. Without a login it holds USER, PASSWORD and LOG IN.

- USER and PASSWORD are boxed fields. The name shows as typed, capitals and small letters, in a regular font; the password shows as stars.
- On a desktop, Confirm on a field starts its typing; Enter ends it (on USER it goes on to PASSWORD), Esc gives it up.
- On Android, Confirm on either field opens a system dialog with both. A password manager set as the system's autofill service can fill them, and may offer to save the login when it is sent.
- LOG IN is offered once both are filled. The password goes to the site over HTTPS and is not kept: the site answers with a token, kept with the user's name in `cheevos.txt` beside the settings file, readable by its owner only. The next start logs in with it.
- A refused login says why in a notice, with the site's own words.
- LOG OUT, behind a question, ends the session and deletes the kept login.

On Linux and macOS the requests use the system's libcurl, loaded at the login (nothing links against it). Without it the page says the device has no HTTPS client.

No request is made before a login: no client, no thread, no connection.

## The page once logged in

The page names the user, then how many of the disc's achievements are earned, then a row for each: earned ones are marked. The help line of the row under the cursor is the achievement's description and its points; Confirm shows it as a notice.

An achievement that reads memory the engine does not serve is dimmed and cannot be earned. The American disc's set has none.

An unlock shows as a notice during play, with a sound: the achievement's badge, its title, the points and the description. The site records it at once. The badges are fetched from the site when the set is loaded and kept in the cache directory; an achievement not earned yet shows its badge in grey.

## Runs that earn nothing

Achievements stand for the game played as the disc has it. A run earns nothing while any of these holds, and the game says so with a notice when the run starts (on the dancer select) or when it happens; the page shows the reason on a line of its own:

- the debug autoplay is on;
- a mod that changes the game is installed (one of textures and translated text alone, a higher-resolution texture pack for instance, does not count);
- a cheat or a handicap is on;
- the stage order is weighted (a setting of the port);
- the debug console ended the round.

The port's picture and sound settings (resolution, renderer, shader effects, frame rate) change nothing here.

## Building without it

`make RETROACHIEVEMENTS=0` (CMake: `-DBUST_RETROACHIEVEMENTS=OFF`) leaves the feature out: rcheevos is not compiled, no request can be made, and EXTRA has no row for it ([Building](building.md)).
