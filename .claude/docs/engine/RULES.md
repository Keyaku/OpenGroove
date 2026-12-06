# The rule tables: what comes from the disc

What the engine's rules take from the disc's EXE and overlays, where each lands in the content root, and what a disc-less build can do about it. Addresses are PAL's (`SCES_013.13`); `game/region.h` translates them on the other editions.

The battle's rules never read the EXE at run time: the extraction writes the tables into the content root (`script/rules.c`), the load reads them into a registry, a battle copies them (`bust_rules_data`, `bust_rules_camdir`). `tests/test_rules.c` compares every table below read back from the content with the EXE's own, on PAL, NTSC-U and the Japanese disc.

A content root without `rules.bdat` loads the engine's default rules (below) and runs the camera director on the engine's own cuts (`STAGES.md`), its neutral pose shipped and the finale's timeline timed on the round's beats.

## Kinds

- **number**: a tuning value or a small table of them. No creative content: a disc-less build can ship its own values, or these as defaults.
- **authored**: the game's design as data (which buttons make which move, the order of opponents, the charts). It is what makes the game this game; a disc-less build needs its own or a mod's.
- **math**: a function's table. Derivable.
- **binding**: ties a rule to this disc's assets (a clip number, a sound cue, a file name). Meaningless without those assets; a replacement asset set brings its own.
- **layout**: where this disc's art sits on its sheets and on screen. Only used with that art.

## Shared tables (`rules.bdat`)

| table | address | shape | content | kind | disc-less |
|---|---|---|---|---|---|
| gauge thresholds | `0x80054f80` | s16[7] | `[rules] level_thresh` | number | ship as defaults |
| matcher slot masks | `0x80055024` | u8[10] | `[rules] slot_mask` | number (the pad's direction pairs) | ship as defaults |
| combo reactions | `0x80054fac` | u16[10] | `[rules] combo_effect` | binding (reaction ids) | with the reaction set |
| the free section's dummy prompt | `0x80055a98` | step record | `[rules] dummy_steps` | number | ship as default |
| ladder | `0x80054ce8` | u8[4][12] dancer ids | `[ladder] row[]`, by dancer code | authored | derivable: any order of the dancers that have a stage; a row drops the dancers the content lacks |
| signature rows | `0x80054e20` | u8[5][3] move ids | `[signature]` (a dancer's `signature_row` picks one) | authored | optional (the 1-in-10 reaction `0x19`) |
| plain move records | `0x80056754` | 36 x {s16 enth, s16 score, steps} | `[moves] move[]` | authored (the button sequences and their worth) | needs a replacement: this is the move list |
| ratan2's table | `0x800608f8` | s16[1025] | `[ratan]` | math (the PsyQ library's; 189 entries differ from the rounded arctangent by 1) | derivable: without it `bust_ratan2` uses `atan2`, rounded |
| camera: neutral pose | `0x80051ae0`, `0x80051af0` | s32[3] x 2 | `[camera] neutral_eye`, `neutral_target` | number | ship as defaults |
| camera: timeline | `0x80051b00` | u16[162] | `[camera] timeline` | authored (the director's cut schedule) | timed per round on the chart's beats (`bust_camdir_beat_timeline`: four beats in, a quarter beat a step, a new section every 32 steps) |
| camera: cut rows | `0x80051590` | u8[7][194] | `[camera] cut[]` | authored | not needed: the director never starts the table camera (`camdir.h` `bust_camdir_table_start`) |
| camera: sine | `0x80051cc8` | s16[5120] | not stored | math: `round(4096 sin(2 pi i / 4096))` equals every entry | computed (`bust_rules_camdir`) |

## Per dancer (`dancers/<code>.bdat`)

| table | address | shape | content | kind | disc-less |
|---|---|---|---|---|---|
| move set | `0x80056d64` | 12 x {s16 enth, s16 score, steps}: 3 chain tiers x 4 | `[moveset] entry[]` | authored | needs a replacement, or `rules = <code>` to share another dancer's |
| free-section matcher lists | `0x80056cf4` | 10 slots of {steps, code} lists | `[free_lists]` | authored (derived from the move set and the plain moves; the decoy entries are the original's) | derived when the file has none ("The engine's default rules"; equal in effect) |
| turn matcher lists | `0x80056d2c` | as above | `[turn_lists]` | authored | derived from the `[moveset]` when the file has none |
| miss clips | `0x80054d18` | s8[8] | `[rules] idle_anim` | binding (clip ids) | with the clip set |
| attack clip and effect | `0x80054fcc` | u8[2] | `[rules] attack_anim` | binding | with the clip set; `0xff` no effect |
| win reaction | `0x80054f90` | u16 | `[rules] win_reaction` | binding (a cue) | 0 |
| HUD name | `0x80054d98` | string | `[rules] hud_name` | text | the dancer's `name` |
| player 1's name x | `0x80054dd0` | s8 | `[rules] name_x_p1` | layout | 0 |
| model scale | `0x80055950` | u8 | `[dancer] scale` | binding (the mesh's size) | with the mesh |
| announcer cues | `0x80059bd0` | u16[2] | `[dancer] announce` | binding | none |
| files | `0x80059510`.., `0x80059970`.. | 8 names | `[costumes]` | binding | the replacement's files |
| rig, hand swaps, shadow nodes, blinks, attack art | the dancer's overlay, run in the emulator | | `[rig]`, `[hand_swaps]`, `[shadow_nodes]`, `[blinks]`, `[attack]` | binding (this mesh's nodes and textures) | none needed for a plain mesh |

A dancer that has no rows of its own names the dancer whose rows it uses: `[dancer] rules = <code>` in `engine/scripts/data/dancers/<code>.bdat` (`.claude/docs/engine/CONTENT.md` "The roster").

## Shared tables outside `rules.bdat`

| table | address | content | kind | disc-less |
|---|---|---|---|---|
| move id to clip | `0x80055884`.. | `moves.bdat` | binding (clip numbers of the 84-clip set) | with the clip set: a replacement dancer maps its clips to the same 84 slots or brings its own table |
| charts | `0x80051530` | `stages/<code>.bdat` `[chart]`, `[alt_chart]` | authored, tied to the song (tick of beat 0, ticks over N beats, the `(turn << 8) \| beats` codes) | the header is the song's tempo (derivable from any song); the move codes need authoring: a custom stage brings its `[chart]` in its `data` |
| stage file, music channels | `0x80059a50` | `[stage]` | binding | the replacement's files |
| stage master volume | `0x80054fc0` | `[stage] master` | number | `0x50` |
| floors, lights, retargets, overlay tables | the stage's overlay, run in the emulator | `[floor]`, `[lights]`, `[retarget]`, `[tables]` | binding | plain values (custom stages) |

## Still read from the EXE at run time

None of these are rules. Each reader has a default when the EXE is absent.

| reader | what | kind | without the EXE |
|---|---|---|---|
| `game/tables.c` `bust_data_load_lang` | the HUD's MISS word and its x for the language (`0x80054fe8`, `0x80054d88`) | text, layout | `MISS` at 108 |
| `game/pause.c` | the pause's words and x per language (`0x800555d4`, `0x800555ac`, `0x80054de0`..) | text, layout | the built-in English |
| `app/practice_screen.c` | the practice screen's words and x per language (`0x80055a0c`..`0x80055a8c`) | text, layout | the built-in English |
| `app/frontend_draw.c` | PUSH START BUTTON, DEMONSTRATION (`0x80055810`, `0x800555c0`) | text | the built-in English |
| `app/hud_art.c` | the HUD sheet's rectangles: name plates (`0x80054ed8`), stock frames, combo glyphs, the banners' and digits' windows per language (`0x80054e30`..`0x80054f74`) | layout of the disc's HUD art | the text HUD (`.claude/docs/engine/CONTENT.md` "Fallbacks") |
| the stage scripts' disc descriptors (`@imm`, `@u8`, ...) | a stage behaviour's parameters in its overlay | binding | plain values in the stage's `.bdat` |

## The engine's default rules

`engine/scripts/data/rules_default.bdat` is a rule set authored for the engine (none of its moves, chains or numbers is read from a disc; a mod replaces the file whole). `script/rules.c`:

- **A content root without `rules.bdat`** loads it as its shared tables (`bust_rules_defaults()` says so): the gauge thresholds (0, 12.5, 25, 40, 55, 75, 100.0), the slot masks (the pad's button pairs), no combo reactions, a one-circle dummy prompt and 35 plain moves of its own (one press to five directions and a face button, ending on circle or cross; longer is worth more).
- **A dancer without rows** (no `[rules]` in its file, no `rules =`; a custom or a glTF dancer, or any dancer of such a root) takes the file's `[moveset]` (12 chain moves of its own, the three tiers' worth shaped like the original's: the first tier little for its first two moves and the most for its last two) and `[dancer]` (miss and steal play move 0, the idle; no attack effect, no win reaction): `bust_rules_default_dancer`, called by the content load after the dancers' `rules =` shares.
- **No move table** (`moves.bdat`): every move id and reaction state plays the clip slot of its name (`content.c` `moves_default`, `STAGES.md` "Without the disc"); a letter's `_alt` plays on a repeated move (the engine's own rule, not the original's preceding-move rows).
- **No ladder row** in any file: one row of the content's dancers in roster order (`bust_rules_default_ladder`).
- **The matcher lists are derived** (`bust_rules_derive_free`, `bust_rules_derive_turn`) for the defaults and for any dancer file with a `[moveset]` but no `[free_lists]` / `[turn_lists]`: each record goes to the slot of its last face button (slot 6 cross, 7 triangle, 8 square, 9 circle: the single-button masks), behind that slot's decoy (the button three times, the triangle four; code -1), the longer records first, then the higher score, then the lower code. The free lists hold the plain moves 1..35, the attack (110, triangle alone) and the steal (170, square alone); the turn lists a dancer's chain entries as codes `50 + 10 * tier + k`. Derived from the EXE's own move records, every dancer's lists on PAL, NTSC-U and the Japanese disc hold the same records per slot, the same decoy first, and every original record's own presses resolve to the same code as in the original lists (`tests/test_rules_default.c`); the original's order within one length is its own, not by code or score, and no record's presses tell the two orders apart.
- Not given by the defaults: ratan2's table (`atan2`, rounded), the signature rows, the charts (a stage brings its `[chart]`), the HUD's art and words (the text HUD). `tests/test_rules_default.c` checks the load, that every default move and chain move is found from its own presses, and the ladder.

## What a disc-less rule set needs

1. Its own or a mod's **move list**: `[moves]` (36 records) and a `[moveset]` per dancer; the matcher lists are derived. The engine's own are the defaults above.
2. A **ladder**: one row of the roster when no file gives one.
3. **Charts**: the header from each song's tempo and length; the turn codes authored per song (a custom stage's `[chart]`).
4. The **numbers** (thresholds, masks): the engine's own defaults above; the neutral camera's two points are shipped (`rules.c` `bust_rules_camdir`).
5. Camera **cuts**: optional. Without them the director plays the engine's own (`game/camcuts.c`); a stage script can drive the camera (`.claude/docs/engine/CONTENT.md` "Cameras").
