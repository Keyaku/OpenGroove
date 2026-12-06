# pcsx-redux as the live oracle

pcsx-redux runs the disc headless and is the source of truth for anything the static reverse engineering cannot settle: what a struct holds mid-battle, what the GTE was given, where an overlay really draws. This document is the method: build, run flags, how to drive the game to a screen, the probe scripts in `tools/trace/` and the pitfalls. The findings it produced are in `Rendering.md`, `decomp/overlay_select.md`, `mechanics/Camera.md` and `decomp/d_80029fb0.md`.

## Setup

- Build from source: the AUR package breaks when the system ffmpeg moves (soname mismatch). Clone `https://github.com/grumpycoders/pcsx-redux` with its submodules, run `git submodule update --init --force --recursive` (the submodules must sit on their pinned commits; a shallow clone leaves them on branch tips and the build fails on missing headers), then `make -j16 pcsx-redux`. After a failed build, delete `objs/`, `deps/` and run `make -C third_party/luajit/src clean` before rebuilding.
- Run: `pcsx-redux -cli [-interpreter] -bios <SCPH7502.BIN> -memcard1=<tmp.mcd> -memcard2=<tmp.mcd> -iso <the EU disc .cue> -run -dofile tools/trace/<script>.lua`.
- The build has no embedded OpenBIOS, so `-bios` is required (a European BIOS, e.g. SCPH-7502). The NTSC-U disc boots on the European BIOS too.
- Use throwaway memory-card files: the emulator rewrites them on exit.
- The Japanese disc's `.cue` names a `(v1.1).bin` that is not there. Give the emulator a scratch `.cue` naming the `.bin` (`FILE "<path>.bin" BINARY`, `TRACK 01 MODE2/2352`, `INDEX 01 00:00:00`), or it runs with no disc (mode word `0x7fffffff` forever). Its menus confirm on Circle (`PROBE_TAPS` with button 13).
- The dynarec is the fast path: drop `-interpreter`. A battle on ROBO's stage with the robots out runs about 20 battle frames a second against about 2 in the interpreter. A boot to a battle (mode 14) is about 3100 frames, so run it in the background.
- A LuaJIT garbage collection during the battle stalls the emulator (inferred: stopping the collector removes the stall). It stops producing vsyncs (the main thread idles at about 17 % CPU, no Lua error) at a battle frame that is the same from run to run and comes sooner the more garbage the probe makes. `collectgarbage('stop')` at the top of the script avoids it. Write per-frame dumps with `ffi.C.fwrite` straight from `PCSX.getMemPtr()` so the garbage stays small. Not known: whether the interpreter's slowness has the same cause.
- The game's rand seed is the BIOS's, at RAM `0x9010` (u32; `decomp/Functions.md` `0x80050250`). Read it at a vsync to replay a frame's random draws.

## How the game is driven

`mode_index` (`0x800674ec`, low 16 bits) says where the game is: 10 main menu, 12 the 1P select, 14 the battle, 15/16 the versus select, 21/22 practice. A tap of Start every 240 frames (`pad.setOverride(3)` then `pad.clearOverride(3)` six frames later) gets through the intro movie, the title and the menu to the select.

- Pad buttons by bit: Select 0, Start 3, Up 4, Right 5, Down 6, Left 7, Triangle 12, Circle 13, Cross 14, Square 15.
- The select's cursor is moved with Down presses (list order `0 2 1 3 4 5 8 6 9 7`).
- Slots 10..13 need the four unlock bytes `0x80051c14..17` set to 1, written only in modes 10 and 12: writing them during boot corrupts memory.
- The versus item of the main menu needs pad 2 connected: `PCSX.settings.pads[2].Connected = true` from Lua.

## Scripts (`tools/trace/`)

| Script | What it does |
|---|---|
| `boot_probe.lua`, `bp_probe.lua`, `bp_probe2.lua` | does the CPU run, do breakpoints fire, can the debugger be enabled at runtime |
| `select_probe.lua` | taps through to the select and logs `mode`, the select's state words and the view origins |
| `select_intro_probe.lua` | reaches the 1P select, stops tapping, logs the intro words every vsync (`decomp/overlay_select.md` "The intro") and writes the 2 MB RAM at the end (the input of `tools/overlay/select_offsets.py`) |
| `select2p_dump.lua` | reaches the versus select and dumps the 2 MB RAM |
| `dancer_probe.lua` | picks a dancer (`DANCER_SLOT`, `DANCER_UNLOCK`) and writes the player-1 CharStruct's node map (`+0x36b4`), shadow list (`+0x36d2`) and head nodes |
| `pair_probe.lua` | the four char-struct slots (`0x800693e8..f4`): kind, side, flag5, root position |
| `gte_dump.lua`, `gte_locate.py`, `light_model.py`, `light_analyze.py` | dump the GTE registers and RAM at a vsync, find where a matrix lives in RAM, and check a model of NCDS/NCDT against sampled ops |
| `light_probe.lua`, `light_trace.lua`, `cop2_census.lua` | breakpoints on the light pass's cop2 ops; the light state over time; a census of cop2 instructions |
| `make_state.lua`, `loadstate.lua` | save-state writer and loader (loading froze the emulation after about 40 frames: re-boot instead) |
| `battle_vram_probe.lua` | taps to the 1P dancer select (mode 12), confirms the default dancer and, once the ladder battle runs (mode 14), writes the VRAM (1024 x 512 x 16 bit) and the RAM at chosen battle frames (`PROBE_FRAMES`, `PROBE_MODE`, `PROBE_OUT`); `vram_to_png.py` turns a dump into the displayed frame |
| `select2p_probe.lua` | reaches the versus select (main menu item 1, pad 2 connected at runtime), logs its state words at every vsync and dumps the RAM over a frame range (`PROBE_AFTER`, `PROBE_DUMP_FROM` / `PROBE_DUMP_TO`, `PROBE_P1` / `PROBE_P2`; the input of `tools/overlay/select_frame.py --ovl SELECT2P`) |
| `dump_split.py` | cuts a `battle_dump.lua` capture (`dump.bin` + `dump.txt`) into another region list's layout, so a replay test written for that `BD_REGIONS` reads it |
| `gte_scan.py` | scans the EXE for COP2/GTE instructions radare2 cannot decode (`ctc2`, `mtc2` / `mfc2`, `lwc2` / `swc2`, the GTE command ops) to locate the pose-compose path |
| `battle_dump.lua` | a 1P battle on `BD_STAGE` with chosen RAM regions written every battle frame (the header comment lists regions, score holding and pokes); details below |

`battle_dump.lua` options:

- `BD_PLAY=1` adds a scripted player 1: it predicts the confirm pulse from the last two and lands its face press 5 frames before it, attacks (triangle) in free sections while its stock lasts (`BD_PLAY_ATTACK=0`: never; `BD_PLAY_MISS=N`: nothing pressed on every Nth pulse, a missed move), then plays the free list's combo (after the last move, the code at its row index when the level allows it, else the one after: `decomp/c_80022958_moves.c`), and plays its turn chains from its turn list read in RAM. Its log goes to `BD_OUT/play.txt`. A round so played, with the pad template `0x800691b0:0x10` among the regions, is what `engine/tests/test_play_oracle.c` replays (`mechanics/Placement.md` "A played round"). `BD_PLAY_MESSY=SEED` makes it a careless player (its own generator, not the game's `rand`): four pulses of ten it presses nothing, enters another code of the list, a random command of up to three d-pad steps and a face button, a lone face button, its press up to 14 frames early or 5 late, or the face step twice.
- `BD_SLOT` picks player 1's dancer (Down presses at the select); `BD_UNLOCK=1` unlocks the four secret slots (PET 12, SHOP 13).
- `BD_WATCH` (`base+off:len,...`, the regions' bases) sets a write breakpoint on each at battle frame `BD_WATCH_FROM` (`BD_FROM`) and logs every write up to `BD_WATCH_TO` (`BD_TO`) to `watch.txt` (frame, pc, ra, address); it needs `-debugger` (and `-interpreter`: the dynarec does not stop on memory breakpoints).
- `BD_FX=KIND[:DELAY]` writes a GPU dump, the RAM and the VRAM `DELAY` (30) battle frames after each start of an effect of that kind on either dancer (`CharStruct + 0x4730`; kind 1 is the hit's orbit) and lists them in `fx.txt`: a capture of a moment whose frame is not known ahead. `BD_ON=0xADDR=VALUE[:DELAY]` does the same when the byte at `ADDR` takes `VALUE` (a beam record's state, an overlay's flag).
- `BD_GPU` / `BD_RAMS` / `BD_VRAM` (frame lists) write GPU dumps, whole RAMs and VRAMs at those battle frames. A GPU dump is read with `ot_packets.py --gpudump FILE 0`, or `1` when frame 0 holds only the dump's start.
- A dump falls at a vsync, inside a game frame (two vsyncs): on a frame's first record the frame's logic is half done (one player's state written, the other's not), so read a frame's state on its second record.
- A run can freeze the game state mid-battle (the dump keeps writing), and the emulator can hang on exit after the quit (kill it).

Scripts write to a directory named by an environment variable (`PROBE_OUT`, `DANCER_OUT`, `S2P_OUT`), never into the repo; RAM dumps and save states are copyrighted content and stay under git-ignored `proprietary/` or `/tmp`.

## Technique: run an overlay's draw function on a real RAM dump

Dump the RAM at an idle frame of the screen, load it as the memory of the emulator harness (`tools/stage/emu_floor.py`, `RealCpu`), point the prim pointer (`0x80056d9c`) at a scratch buffer, run the overlay's per-frame function and record the `SetSprt` packets (and `SetDrawMode`, `0x8004fd40`, whose a3 is the texture page). Every animation word, material descriptor and palette is the real one; the harness only invents the prim buffer and stubs the EXE calls. The 1P and versus select layouts come from it. `tools/overlay/overlay_draw_emu.py` and `adver_menu_layout.py` are the seeded variant (for a screen that cannot be reached).

## Gotchas

- A Lua breakpoint callback returning `false` deletes the breakpoint; return `true` to keep it (it does not pause).
- Exec breakpoints need the debugger: `-debugger`, or `PCSX.settings.emulator.Debug.Debug = true` at runtime (boot fast, switch on late). In a battle the debug-mode interpreter stalls after about a hundred cop2 ops, so prefer reading RAM or GTE registers at a vsync.
- `PCSX.GPU.takeScreenShot()` crashes the process; probes read numbers instead of screenshots.
- The CPU registers visible at a breakpoint on a cop2 instruction have load-delay artefacts (the third vertex of an `NCDT` is stale).
- Never start a probe with a leftover `/tmp/dis.py` (or any file named like a standard module) beside the script: Python imports it.
