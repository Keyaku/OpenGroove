# RetroAchievements

The original game's achievements on [RetroAchievements](https://retroachievements.org), earned in the engine in casual mode. `src/cheevos/cheevos.[ch]` over rcheevos 12.5.0 (`third_party/rcheevos`, MIT, vendored unchanged: the achievement runtime, the server API, `rc_client` and rhash's MD5; the disc readers, the libretro helper, the editor API and the validator left out). `tests/test_cheevos.c` checks all of it against a canned server.

## The build option

Built in by default. `make RETROACHIEVEMENTS=0` (CMake: `-DBUST_RETROACHIEVEMENTS=OFF`, the desktop, Android and iOS builds alike) leaves it out: `BUST_CHEEVOS` is not defined, rcheevos is not compiled, `src/cheevos/cheevos.c` is its stubs (no client opens), `cheevos_http.c` has no system client (libcurl is never loaded), `bust_cheevos_app_start` returns NULL, and EXTRA's row is not listed (`visible = retroachievements`, a menu condition true in a build that has it). The tests of the feature skip.

## The rules a port follows

RetroAchievements' own page, [Recompilations and decompilations](https://docs.retroachievements.org/general/recomps-and-decomps), covers "game recompilations, decompilations, and unofficial ports":

- The original game's existing set, in casual mode, with no approval. No hardcore unlock and no leaderboard entry is ever sent (leaderboards are hardcore only). `bust_cheevos_open` switches hardcore off right after `rc_client_create` and nothing switches it on; `test_cheevos` fails on any request carrying `h=1`.
- The set as the server gives it, judged by `rc_client`: no condition is written into the engine and no trigger logic is the engine's own.
- The game is known by the hash of the player's own disc, never by a game number in the code.
- Every request carries one stable User-Agent, `OpenGroove/<numeric version> (<system>) rcheevos/<version>` (`bust_cheevos_user_agent`: the build's version without its `v` and anything after the numbers).
- The password is used once; the user name and the token the login returns are what is kept.
- `rc_client_do_frame` runs once per frame of the console's game (`bust_cheevos_frame`), `rc_client_idle` while none passes.

## The disc's hash

rcheevos' PlayStation recipe (`rc_hash_psx`, `src/rhash/hash_disc.c` upstream): the MD5 of the boot file's name (`SYSTEM.CNF`'s BOOT line without `cdrom:\` and `;1`), then the executable from its first byte as far as its header says (the little-endian word at offset 28, plus the 2048-byte header). `bust_cheevos_hash` makes it from the boot file's bytes. Both the PAL and the NTSC-U executables are 335,872 bytes and are hashed whole.

The server's answer to `dorequest.php?r=gameid&m=<hash>` (no login needed; a browser's User-Agent is refused with 403, the port's is answered):

| Disc | Boot file | Game |
|---|---|---|
| NTSC-U | `SCUS_942.63` | 16698 |
| PAL | `SCES_013.13` | 0 (the hash is linked to no game) |

A PAL disc therefore has no achievements. The set's conditions are written against the NTSC-U build's memory.

## The console's memory

`rc_client` reads memory by RetroAchievements' numbering for the PlayStation (rcheevos `consoleinfo.c`): 0x000000 to 0x1FFFFF is main RAM (the console's 0x80000000 on), 0x200000 to 0x2003FF the scratchpad (0x1F800000 on). The engine keeps no console memory, so `cheevos.c` serves one: 4 KiB pages made when first declared, each byte with a bit saying whether it is served.

- `bust_cheevos_poke*` take the console's own addresses (main RAM through KUSEG, KSEG0, KSEG1 and its mirrors up to 8 MiB; the scratchpad), little-endian, and declare what they write; `bust_cheevos_map` declares a range without writing it.
- A read of a byte nothing declared returns fewer bytes than asked. `rc_client` then marks the address invalid and switches off every achievement that needs it (state `DISABLED`, `bust_cheevos_achievement.unsupported`), so an address the engine does not serve can never unlock anything by reading as zero.

## The memory map

`src/app/cheevos_map.[ch]` writes the engine's state at the original's addresses (PAL's, moved to the running edition's by `bust_ra`), in the original's layout, as the console holds it at a vblank. It declares only these bytes; a condition on any other address stays unserved.

| PAL | NTSC-U | Bytes | What | From |
|---|---|---|---|---|
| `0x80000000` | same | 1 | the BIOS's word at 0: 3 (every full RAM dump under a retail BIOS, twelve of them) | a constant |
| `0x800615b8` | `0x80061560` | 2 | `scene_kind` | the select's kind, below |
| `0x80068498` | `0x80068440` | 2 | `beat_counter` | the beat clock's phase |
| `0x80068752` | `0x800686fa` | 1 | `stage_id` | the ladder's |
| `0x80068754` | `0x800686fc` | 2 | `alt_costume[2]` | the ladder's; 0 in a select |
| `0x8006875c` | `0x80068704` | 1 | `beat_gate`, its low byte | the round, below |
| `0x80068762` | `0x8006870a` | 1 | `difficulty` | the option outside a round, the ladder's in one |
| `0x80068763` | `0x8006870b` | 1 | `chart_cursor`, the ladder's step | the ladder's |
| `0x80068768` | `0x80068710` | 1 | `hud_prompts_on` | the option (PROMPTS) |
| `0x80068770` | `0x80068718` | 8 | `moveset_index[2]` | the ladder's |
| `0x80097a78` | `0x80097a20` | 1 | `loader_stage_id` | the ladder's stage |
| `0x800687b0 + 0x14 p` | `0x80068758 + 0x14 p` | +0 (2), +6 (2), +0xe (2) | PlayerState `p`: the last move, the flags, the energy (the attack stock) | the round, below |

Every global of the table sits 0x58 lower on NTSC-U (`decomp/map_ntsc/globals.tsv`). The NTSC-U disc's set reads these and two more, in achievements the server marks unofficial (not loaded): a word of overlay code at `0x800a9fb2` and a byte of the stack at `0x801fff48`, neither served.

### The game's part

`bust_cheevos_game`, filled by `main.c` (`cheevos_game`) on every pass and after every tick of a round:

- `scene_kind` is the kind of what runs: a select screen sets its own (1 the ladder, 2 versus, 3 practice, 4 the Dance View, as the main menu's dispatch does) and clears both costume flags (SELECT's init); a round keeps the kind it was started with. The rounds the original has not are kind 0, the value the attract battle and the boot leave: Free Play, the Tutorial, a network round, the attract battle, a round started by the console or `--battle`.
- A run that uses what the original has not and that changes the play is served as kind 0 from then to its end: the slot's cheats and handicaps (`bust_mods_any`), Story's weighted stage order, an installed mod that changes the game (below), the debug tools' autoplay, the console's forced end. The player is told (`cheevos_tell`, with a set loaded): a notice `THIS RUN EARNS NO ACHIEVEMENTS` with the reason, once a visit of a select of the original's kinds (where the choice can still be undone) and when a run in play is marked; the reasons are `cheevos_unfair_why`'s lines (a new restriction is one more), the first that holds: DEBUG AUTOPLAY IS ON, A MOD IS INSTALLED, A CHEAT OR HANDICAP IS ON, WEIGHTED STAGE ORDER, and for the forced end THE CONSOLE ENDED THE ROUND. The page shows the standing reason as a heading `NO UNLOCKS: <reason>` under the count (`bust_cheevos_page_note`).
- In a round the costume flags, the move sets, the stage and the ladder's step are the battle's ladder (`bust_ladder`); the screens between rounds keep the last values, as the console does. A run's last win leaves the step at its count through the ending.

- A mod that changes the game: `bust_modfiles_unfair() > 0` (`script/mod_files.c`). A mod is fair, and leaves the achievements alone, when every file of it is of a kind that changes what is seen or read and not the play (`bust_modfiles_rel_fair`): `textures/…` (higher-resolution textures included), `lang/…`, `data/text.bdat`, its `mod.bdat`, and a top-level README, LICENSE, `*.md` or `*.txt`. Any other file (a script, a model, a sound, a chart, a setting's data) makes it one that changes the game. GAME DATA's table says the same of a pack that holds a mod (`DISTRIBUTION.md` "The packs' folders"). `tests/test_packs.c` checks both kinds.

### The round's part

`bust_cheevos_round`, made by `bust_cheevos_round_tick` after each battle tick. The console runs its rules once a game frame, two vblanks (`mechanics/Timing.md`), and its memory read at a vblank shows it: the round's bytes are taken on the even ticks and stand for both vblanks, so a one-frame bit of the flags or the gate is there for two.

- The PlayerStates are the engine's (`bust_player_state`) at the even tick.
- The gate's low byte is the engine's gate (the beat, the confirm, the turn, the code edge, the stream's end) with the two bits `beat_handler` (`0x80021a28`) also keeps there: `0x10` on a beat whose counter is a multiple of four, and `0x80` while the clock is within `pad_scan_frames` (10) ticks before the instant the next confirm arms (`beat_times[threshold - 1] + 5`), that instant included, judged before the confirm moves the threshold on.
- The first onset is taken a game frame after the clock reaches it: the counter's first step and its beat bit come two vblanks after the engine's, every later one with the engine's.
- At the stream's end the frame of the last confirm has the confirm and the end bits and the PlayerStates the confirm left (the engine has dropped the combos by then; `bust_battle_state.ps_at_end` keeps them); the next frame keeps the gate and has the dropped combos; from the third the beat and confirm bits are off (`battle_phase_song_end`, `0x80021d04`).
- Against a CPU, the frame of a confirm is half done at its first vblank: the CPU side's last move shows from the second.

`tests/test_play_oracle.c` compares these bytes with nine per-vblank captures of the real game (PAL; 6080 to 7164 vblanks each): the gate, the beat counter and both energies are equal on every vblank; a last move or a flags word differs on at most 17 vblanks of a round, all on a confirm's frame (where the vblank falls inside that frame's rules depends on the emulator's timing: one side's state can be a vblank behind, or show a bit the frame clears before its end). With the NTSC-U disc's set under `proprietary/re/ra/` (`tools/dev/ra_set.py`), the test also has the client judge that set on the map's bytes and on the captures': in the nine rounds the same achievements unlock, on the same vblank. `tests/test_cheevos_map.c` checks the addresses of both editions and each rule above without a disc.

`tests/test_cheevos_game.c` runs the game itself on `scripts/auto/cheevos.lua` against a server of its own on the loopback, with a set of the test's conditions on PAL's addresses: the 1P select left with costume B unlocks on the costume flag rising in the ladder's scene, a Story round in play unlocks on a bar's gate (two vblanks), and after the console's forced win the ladder's step unlocks only the achievement that asks for scene kind 0; every unlock reaches the server as a casual one. A second run, on the login the first kept, opens the page ("The page") by `scripts/auto/cheevos_page.lua`.

### The frames

In a round every battle tick is a console frame: `bust_cheevos_app_tick` writes the memory and judges one frame after each tick (`main.c` `cheevos_round_tick`), and the pass counts none by the clock while ticks come. Elsewhere (the menus, a pause, a loading page) the pass judges the frames the clock gave, on the memory as it stands.

## The client

`bust_cheevos` wraps one `rc_client_t`, run on one thread. It makes no connection: each request (`bust_cheevos_request`: the URL, the POST body and its type, the User-Agent) goes to the caller's `send` with a number, and the answer comes back through `bust_cheevos_answer` (status 0 for no answer, which the client retries). Up to 16 requests wait at once; one more is answered as a retryable failure. What happens is read as events (`bust_cheevos_next_event`): a login or its refusal, the set loaded or absent, an unlock (the achievement's number, title, description and points), the set completed, the server away and back. `bust_cheevos_achievements` lists the loaded set.

## The requests

`src/cheevos/cheevos_http.[ch]` makes the client's requests off the main thread with the system's own HTTPS client; the engine carries none. `bust_cheevos_http_send` (the `send` given to `bust_cheevos_open`) copies a request and queues it to two workers (`util/jobs.h`); `bust_cheevos_http_pump` hands the answers that arrived to `bust_cheevos_answer` on the caller's thread. A request gives up after 10 s without a connection or 30 s in all, and an answer is cut off at 8 MiB.

| System | Client |
|---|---|
| Linux, macOS | the system's libcurl, loaded when the client opens (`dlopen` of `libcurl.so.4`, on macOS of `/usr/lib/libcurl.4.dylib`, which the loader has without a file there; `BUST_LIBCURL` names another; its easy interface by the option numbers of `curl/curl.h`): nothing links against it, and a machine without it has no RetroAchievements |
| Android | the platform's `HttpURLConnection` through the app's `BustHttp.request` (`ports/android/java`), called over JNI from the worker's thread (attached by `SDL_GetAndroidJNIEnv`); the class is found through the activity's class loader (`util/android_jni.h`) when the client opens. The answer comes back as one byte array: the status in four bytes, most significant first, then the body |
| Windows | WinHTTP (`winhttp`, linked), synchronous on the worker's thread: a session a request with the system's proxy settings, the texts converted from UTF-8 to UTF-16, the request's object the URL's path with its query |
| iOS | `NSURLSession` (`src/cheevos/cheevos_http_ios.m`, built by `ports/ios/CMakeLists.txt`): a session a request without cookies, cache or kept credentials, the worker's thread waiting for its handler |

`tests/test_cheevos_http.c` runs a login through it against a server on the loopback: a POST to `/dorequest.php` with the User-Agent and the form's type and escaped body, the answer logging the client in; then no server, which fails the login. Linux, Android and Windows' requests have run; the macOS and iOS ones are compiled (the iOS app by `ports/ios/build.sh`, `cheevos_http.c` for `aarch64-macos`) and have not run on a device.

## The badges

An achievement's picture, a 64 x 64 PNG of 8-bit RGB (all 24 of the NTSC-U disc's set, each also with a `_lock` version the engine does not ask for), is at the address the set gives (`BadgeURL`, else the site's image server and the badge's name; `bust_cheevos_badge`). `src/app/cheevos_badge.[ch]` fetches them once the set is loaded, two requests at a time (`bust_cheevos_http_fetch`, the client's own workers, each answer handed out by the same pump), and keeps the files as they came under the cache directory (`badges/<name>.png`, `paths.h` `bust_cache_dir`), so a later run asks for none; the site gives a changed picture a new name. An address is taken over https only (and from the test's own server), a name of letters, digits, `_` and `-` only, and an answer is kept when the engine's PNG reader takes it at 256 pixels a side or less. One that cannot be fetched is left out of that run. Nothing is held in memory but the picture of the notice on the screen.

The notice of an achievement (earned just now, or shown by Confirm on its row) has the picture at its left, three of its lines tall and 1.5 units wide a line (`main.c` `notice_picture`, `notice_picture_draw`; halved where the screen has less than three quarters of its lines for it); one not earned yet has it in grey at half the brightness. An achievement earned is heard too: `ui_sounds.c` `bust_ui_sound_unlock`, the engine's own (three quick notes and a held one, an E major chord), made when the set is announced, so an unlock in a round costs a copy.

`tests/test_cheevos_http.c` fetches pictures through the cache from a server on the loopback (each once, a kept one never again, a page in a picture's place and a missing one not kept, other addresses never asked); `tests/test_cheevos_game.c` checks that the set's four are fetched in the first run and none in the second, and finds the picture in a shot of the page's notice, 54 units by 36 lines.

## The app

`src/app/cheevos_app.[ch]`, driven from `main.c`. It starts after the window's boot when `cheevos.txt` beside the settings file names a user and a token ("user NAME", "token TOKEN", a line each, mode 600), or with `--ra-login USER` and the password in `BUST_RA_PASSWORD`, or later when the page's LOG IN is confirmed ("The page"); never in a windowless run, and in an automated one only against a test's own server (`BUST_RA_HOST`; a script reads the loaded set's count as `state().cheevos`). Without either nothing is created: no client, no thread, no request. A login by password writes `cheevos.txt` with the token the server returned; the password is not kept.

- Each pass of the main loop (`bust_cheevos_app_pass`): the answers are pumped, the set is asked for once logged in and the disc's boot file can be read (`bust_exe_file`, hashed under the edition's boot file name; the memory map is declared then, the edition being known), and the console's frames that passed are judged: a round's ticks ("The frames"), else the time since the last pass at the edition's rate (`bust_region_hz`), at most 8 a pass. Without a loaded set the client idles.
- The loops that hold the main loop once the client is there (the title's logos and opening movie, an ending) make the same pass each frame they draw (`cheevos_background`), on the memory as it stands; what there is to tell the player waits for the main loop. The boot's own logos and movies come before the client starts.
- What the player sees are notices (`notice_set4`): the set loaded with its count and CASUAL MODE, a disc without achievements, an unlock (title, points, description), the set completed, a failed login. The log says more (`ra:` lines): the User-Agent, the set's count with how many are earned and how many read memory the engine does not serve. `BUST_RA_LOG=1` adds the client's own account; `BUST_RA_HOST` names another server.

Checked with the game off screen against a local server answering `login2`, `achievementsets` and `startsession`: a password login, the set of the NTSC-U disc's hash loaded and announced, the session started with `h=0`, `cheevos.txt` written with mode 600, and a second run logging in by the kept token. Against retroachievements.org with the NTSC-U disc: the set loads with none of its achievements on memory the engine does not serve. On Android (the debug APK on a PowerVR handheld, the requests through `BustHttp`): the login typed on the page, the set loaded and listed, a start on the kept login, and a refused password typed with the system's keyboard, shown as the site's own sentence.

## The page

EXTRA's RETROACHIEVEMENTS row opens a settings page the engine builds (`src/app/cheevos_page.[ch]`, hooked in `bust_option_page_rows` beside SHADERS; `MENUS.md` "The list component"). Its source is the running game's `bust_cheevos_app` (`bust_cheevos_page_bind`, from `main.c` after the start), read through `bust_cheevos_app_state_of`:

| State | Rows |
|---|---|
| off (nothing started: no kept login, or no HTTPS client), the login failed, logged out | a heading saying so, USER and PASSWORD (each a typed field), LOG IN |
| logging in | one heading saying so |
| logged in, no disc yet / the set asked for / the disc has no set | heading `LOGGED IN AS <user>`, a heading saying so, LOG OUT |
| the set loaded | heading `LOGGED IN AS <user>`, heading `<earned> / <count> EARNED`, a row an achievement, LOG OUT |

- The login is typed with the system's keyboard. Confirm on USER or PASSWORD (`ra_user`, `ra_pass`) starts the typing of that field (`bust_cheevos_page_typing`: 1 or 2) and a second Confirm ends it; while it lasts the keyboard is the field's (`cheevos_typing` in `main.c`: its keys are no buttons, Esc and BACK's key do not leave), the typed text and Backspace go to `bust_cheevos_page_type`, Enter goes from the name to the password and ends the password's, Escape ends either. A phone's or a tablet's keyboard is shown for the field and put away after it (`bust_platform_console_keyboard`; the password's is `bust_platform_password_keyboard`, SDL's hidden-password type); from the name's field to the password's it comes back 12 frames after it went down: Android, asked to hide and show in one frame, ends with it hidden). A name takes printable ASCII without spaces; a password takes anything typed and shows as stars. LOG IN (`ra_login`, dimmed until both are there) hands them once to `main.c` (`bust_cheevos_page_take_login`, `cheevos_login`): `bust_cheevos_app_login` on a client that runs, else `bust_cheevos_app_start` with them (a device without an HTTPS client gets a notice). The page's copy of the password is wiped when it is handed over and when the page is left (`bust_cheevos_page_leave`); `main.c` wipes its own after the call. The token the login returns is kept as the command line's is.
- **The fields.** USER and PASSWORD are rows whose value is a typed field (`bust_page_row.field`: 1, 2 while typed into; the list's widget `BUST_FE_WIDGET_FIELD`, `frontend_draw.c` `draw_field`): an opaque box `BUST_FE_FIELD_W` (132) units wide at the value's place, its rim grey, white on the cursor's row and gold while typed into, the text in the fallback font DotGothic16 (`FONTS.md`) at the value font's cell height + 2, so capitals, small letters and the punctuation the menus' face lacks show as typed. A text wider than the box shows its end; a caret blinks after it while it is typed. Without the font's file the box holds the text in the menus' face. The layout records the box as the plate `field`.
- **The system's dialog.** Where the system has a login dialog its password managers fill (`bust_platform_has_login_dialog`: Android), Confirm on either field opens it in the fields' place (`bust_cheevos_page_set_system_dialog`, `bust_cheevos_page_take_dialog`; `BustActivity.loginDialog`): an `AlertDialog` with two `EditText`s carrying the autofill hints `AUTOFILL_HINT_USERNAME` and `AUTOFILL_HINT_PASSWORD` (API 26 on), the name typed so far in the first. Its LOG IN (or the keyboard's Done on the password) commits the autofill session (`AutofillManager.commit`, so a manager may offer to keep the login) and hands both to the engine (`nativeLoginEntered`, `bust_platform_take_login`), which fills the page's fields and logs in (`bust_cheevos_page_set_login`: nothing without a password); BACK or a tap outside answers nothing. The dialog's words are the page's, in the game's language. The kept copies of the password are wiped as they are handed on. iOS has no such dialog: the page's own fields take the login. Checked on Android (the debug APK on a PowerVR handheld, Vulkan): Confirm on USER opens the dialog with the two fields (the second a password field) and the page's words; a name and a password typed there and sent fill the page's USER field as typed (mixed case, `_`, `.`) and reach the login; the box is drawn 244 x 42 pixels at 1280 x 720 with the text inside it. No autofill service was installed on that device: a manager filling the fields is not checked.
- An achievement's row is an action `ra_<id>` whose label is the server's title in the menus' capitals (a character outside ASCII, or `&`, becomes a space; cut at a label's 39 characters), marked when earned. Its help is the description with the points (`bust_cheevos_page_help`, drawn by `draw_menu_help` as the server wrote it, untranslated). Confirm on it shows the same as a notice (`bust_cheevos_app_show`: EARNED or NOT EARNED YET, the title and points, the description).
- A row whose achievement reads memory the engine does not serve is dimmed, with the reason as its lock text.
- LOG OUT asks first (`LOG OUT?`); YES calls `bust_cheevos_app_logout`: the client logs out (the set goes with it), `cheevos.txt` is deleted, waiting notices are dropped. The client object stays for the run, in the logged-out state.
- A list longer than the page's rows (`BUST_PAGE_ROWS`) is cut; LOG OUT keeps its row.
- The page's change key folds the state and each achievement's id and earned flag (`bust_cheevos_page_fold`), so an open page follows a login that arrives, a set that loads and an unlock.

The page's and the notices' words are in the port's languages (`scripts/lang/<letter>.txt`, the help's sentences in `<letter>_text.txt`); a server's text (a title, a description, a user's name, a failed login's reason) shows as the server wrote it. A label the page composes takes the language's words first and cuts the name to what room is left. The notices' 5 x 7 face has no accents: their words go through `bust_tr_plain` (the accent codes dropped). rc_client's own entry in a set while the server does not know the client's User-Agent (id 101000001, "Unknown Emulator") is told as it fires and is neither listed nor counted (`bust_cheevos_achievements`).

Checked by `tests/test_cheevos_map.c` (the rows in each state from a client on a canned server: capitals, marks, the dimmed row, LOG OUT kept by a cut list, nothing bound, the fields as typed, the system dialog's answer), `tests/test_ui_layout.c` (the page with a set of 24 long titles and without a login, at every size and language of the other pages) and `tests/test_cheevos_game.c`: its first run logs in by typing the name and the password on the page (the name as typed, Backspace, Enter between the fields, the stars), its second, on the kept login, opens the page from EXTRA (a row for each achievement, a press shown as a notice, LOG OUT's NO and YES, the kept login deleted, the login offered again).
