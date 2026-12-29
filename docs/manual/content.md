# Content

The engine's core is C: the file formats, the GTE arithmetic and projection, the renderer, the music and the mixer, the dancers' rigging and posing, and the battle's rules (the beat clock, the matcher, scoring, the AI, the turns). Everything that says what this game is, and how a stage or an effect behaves, lives outside that core as content, in three kinds:

- **Data**: plain-text `.bdat` files the C core reads. Numbers, names, tables and references to art; no code and no expressions.
- **Behaviour**: Lua 5.4 modules that take their parameters from the data files: a stage's moving parts, a dancer's attack effect, a menu row's action. The Lua side is [scripting.md](scripting.md).
- **Art**: files in formats the engine reads (PNG, JPEG inside glTF, glTF 2.0 binaries, WAV and FLAC).

Content comes from three places, read in layers: the files the extractor generates from the player's disc, the engine's own hand-written files, and the enabled mods. Generated content is game data: it lives in the content root beside the disc tree and is never committed. The research record's full account is [CONTENT.md](../../.claude/docs/engine/CONTENT.md).

## The content root and its layers

### The three layers

| layer | where | what | written by |
|---|---|---|---|
| generated | the content root | the stages, dancers, moves, rules, song table, edition, and per language the front end's tables and fonts | the extractor, from the disc and its executable |
| the engine's | `engine/scripts/` | stage traits and behaviours, dancer traits, menus, words, translations, layouts, art manifests, Lua modules | by hand, committed |
| a mod's | `<config>/mods/<name>/` | any file at the engine's paths, custom stages and dancers, textures | the mod's author |

A data file of the engine (`data/menus/main.bdat`, `data/text.bdat`, a stage's `data/stages/<code>.bdat`) is looked up through the mods first: the winning mod's copy replaces the engine's whole, with no merging, so the file a modder reads is the file that runs. Only a stage's data is merged, key by key, across the generated file and the hand-written ones ("Stages" below). How mods are found, ordered and packed is [modding.md](modding.md).

### Where the content root is

The content root is found, in order:

1. `$BUST_SCRIPTS`, when set.
2. For a disc tree inside a directory named `disc` or `discs`: `<that directory>/../scripts/<tree name>`. A tree at `disc/pal` has its content at `scripts/pal`.
3. For any other disc tree: `<tree>/../scripts`.
4. A pack with no disc tree: `<data dir>/scripts/<the edition's boot file>/` (`scripts/SCES_013.13/` for the European disc).

A disc given as an image is unpacked to `<data dir>/discs/<image name>/`, so rule 2 puts its content at `<data dir>/scripts/<image name>/`. Two editions never share a root. The language's part of the content is the root's subdirectory `language-<e|f|g|i|s>/`.

### Where the engine's scripts are

`$BUST_ENGINE_SCRIPTS`, else the `scripts/` directory beside the build directory (`engine/scripts` for `engine/build/bust_a_groove`), else the source tree's `engine/scripts`, whose path the build records (for a binary copied out of the tree).

| path under `engine/scripts/` | holds |
|---|---|
| `data/stages/<code>.bdat` | a stage's traits, behaviours and C modules |
| `data/dancers/<code>.bdat` | a dancer's traits, attack effect, secondary motion |
| `data/menus/<list>.bdat` | the front end's lists and settings pages, the help texts |
| `data/roster.bdat`, `data/select_order.bdat`, `data/story_order.bdat` | custom dancers, the selects' orders, the weighted story order |
| `data/rules_default.bdat` | the engine's own rule set, for content without the disc's |
| `data/text.bdat`, `data/labels.bdat` | the engine's words by id, the words on the disc's text-bearing images |
| `data/layout/<set>.bdat`, `assets/art/<set>.bdat`, `assets/icons/` | where the screens draw, which archive entries the front end's pictures are, the controller icons |
| `assets/lore/dancers.bdat` | the dancers' notes beside their cards in the manual, every language in one file; shown only with the disc's pictures |
| `stages/*.lua`, `stages/horizon/`, `stages/debug/` | stage behaviour modules, the sky band scripts, the debug stage's package |
| `effects/*.lua` | dancer attack effects |
| `auto/*.lua` | automation scripts ([testing.md](testing.md)) |
| `lang/<l>.txt`, `lang/<l>_text.txt` | translations of words and of sentences |
| `shaders/` | shader effects ([rendering.md](rendering.md)) |
| `custom_stages.lua` | custom stage definitions (empty in the engine) |

### Where a module is found

`require` searches only the script roots, in this order: each enabled mod's directory (in the mods' load order), the engine's scripts, the language's content directory, the content root. A module name maps to a path with dots as directories: `stages.video_wall` is `stages/video_wall.lua` (or `stages/video_wall/init.lua`) under the first root that has it. A mod's module therefore replaces the engine's module of the same name, and a hand-written module can wrap generated content.

## The `.bdat` grammar

A `.bdat` file is line-based UTF-8 text. `#` starts a comment to the end of the line. There is no nesting beyond a section and its lines. One file is one thing (a stage, a dancer, a menu list, the move table), and the reader of that kind knows its sections and columns.

```
# a dancer's traits
[dancer]
stage = FRIE                  # a word
name = "TEST DANCER"          # a quoted string
stand.x = 600                 # a dotted key nests: stand = { x = 600 }
props = true                  # a boolean
announce = 0x20 0x21          # several values make a list

[effect]
script = effects.example
arms[] = 5 0x1000             # [] appends: arms = { { 5, 0x1000 }, { 3, 0x800 } }
arms[] = 3 0x800

[hand_swaps: command body_node replacement]
0x3   7   9
0x4   7  11
```

### Sections and tables

- `[name]` opens a section of `key = values` lines.
- `[name: col col ...]` opens a table: every following line is a row of whitespace-separated values, one per named column. The header documents the columns, and a row with more or fewer values than columns is an error.
- A key line in a table, or a bare row in a key section, is an error.
- A section's name is one word; so is a key.
- A section may repeat. `[behaviour]`, `[module]`, `[retarget]`, `[cycler]` and the menus' `[row]` are read in file order, each occurrence one item.

### Values

- Integers: decimal, `0x` hexadecimal, negative (`-1`, `-0x40`).
- Words: anything else without spaces (`FRIE`, `stages.billboards`, `additive`, `5.0`). A reader that takes a fraction (a chart's `bpm`, `first_beat`) parses the word.
- Strings: `"quoted"`, which may hold spaces. There are no escapes: a string cannot hold a quote.
- `true` and `false` are booleans where the reader converts to Lua.
- A word starting with `@` is a disc descriptor (below).

### Keys

- A key with one value is a scalar, with several a list.
- `key[] = values` appends one item to the list `key`: one value as itself, several as a list of their own.
- `a.b = values` sets `b` in the table `a`, making it when absent. `a.b[]` appends inside it.

### Errors

The parser stops at the first error and names the file and the line: a section without its `]`, a table without columns, an unclosed string, a row of the wrong length, a line before any section. A reader's own errors (an unknown value, a value out of range, a required key missing) name the file, the line and the field the same way.

### In Lua

When a section reaches a script (a `[behaviour]`'s `self.params`, an `[effect]`'s, a menu row's), it is a Lua table: a key section is a table of its keys, a table section is an array of rows, each row a table keyed by its column names. Descriptors are resolved to plain values before the script sees them.

### Disc descriptors

A parameter in a stage's hand-written data may name where the stage's overlay holds a value instead of stating the value. A descriptor is one token starting with `@`; `src/script/disc_params.c` resolves it when the behaviour instance is made, so the script receives a plain number or list.

| descriptor | resolves to |
|---|---|
| `@imm(ADDR[,shr=N][,neg][,wide])` | the immediate operand of the instruction at `ADDR`: sign-extended for `addi`/`addiu`/`slti`/`sltiu` and load/store offsets, zero-extended for `andi`/`ori`/`xori`, `lui`'s shifted by 16 (`wide` adds the next instruction's immediate: a 32-bit constant), negated with `neg`, then shifted right by `N` |
| `@node(ADDR)` | `@imm(ADDR,shr=8)`: a node index from a `0x100 * n + field` offset |
| `@shamt(ADDR)` | the shift amount of the shift instruction at `ADDR` |
| `@u8(ADDR[,N[,GROUP[,KEEP]]])`, `@s8`, `@u16`, `@s16`, `@u32`, `@s32` | one value of that type at `ADDR`, or `N` of them; with `GROUP`, nested in lists of `GROUP`, keeping the first `KEEP` of each |
| `@seq(FIRST,STEP,N,TO)` | the list `FIRST, FIRST + STEP, ...`: `N` values, or those before `TO`; each argument a number, a descriptor or `-` (none) |

```
[behaviour]
script = stages.example
node = @node(0x801e1000)          # the node the overlay's code indexes
cells = @u8(0x801e4000,0x40)      # 64 bytes of an overlay table
rows = @seq(@imm(0x801e1100),1,-,@imm(0x801e1108))   # a loop's bounds read from its instructions
```

Addresses are the PAL executable's overlay addresses; another edition's are mapped through its region map. A descriptor that cannot be read resolves to nil and is reported, and the stage's behaviours are left out while the stage itself stays.

The extractor records the overlay bytes that every disc stage's hand-written descriptors read and writes them into the generated stage file as `[disc_bytes: offset bytes]`. A round resolves descriptors from those bytes and opens the overlay only for a read they do not hold (a mod's new descriptor, a root extracted before the descriptor existed).

## Generated content

### The files

| file | holds |
|---|---|
| `stages/stages.bdat` | `[stages: id code]`: the disc's stages in id order |
| `stages/<code>.bdat` | `[stage]` (id, code, stage file, music channels, master and alternate volume, shadow rule), `[sounds]` (the stage's sound banks), `[chart]` and `[alt_chart]`, `[cue_remap]`, `[floor]` and `[floor_tiles]`, `[lights]`, `[retarget]` (repeated), `[tables]` (named overlay tables), `[disc_bytes]` |
| `dancers/dancers.bdat` | `[dancers: id code]`: the disc's dancers in id order |
| `dancers/<code>.bdat` | `[dancer]` (id, code, scale, name, announce cues, voice banks, node maps, shadow nodes), `[costumes: costume player texture mesh]`, `[rig]`, `[rig_writes]`, `[hand_swaps]`, `[shadow_writes]`, `[blinks]`, `[palette_copies]`, `[attack]` art, and the dancer's rule rows (`[rules]`, `[moveset]`, the matcher lists) |
| `moves.bdat` | the move id to clip tables: commands, `[alternates]`, solos, states, two-part moves |
| `rules.bdat` | the shared rule tables: gauge thresholds, matcher masks, combo reactions, the ladder, signature rows, the plain moves, the arctangent table, the camera director's tables |
| `music.bdat` | `[songs: song file channel seconds]`: the edition's XA song table |
| `edition.bdat` | `[edition]`: the edition the root comes from: region, boot file, tick rate, content version |
| `version.bdat` | `[content] version`: the format version |
| `language-<l>/frontend.bdat` | the four UI fonts' glyphs and faces, the credits' font, the Dance View's tables, and (where the disc has its option screen) the option pages' primitives, texts and tests |
| `language-<l>/fonts/` | the menus' letters cut from the language's sheets |
| `language-<l>/version.bdat` | the language part's format version |

Everything generated is `.bdat`; the extractor writes no Lua. The extractor stops rather than write a text the grammar cannot hold (a quote, a control character).

### The extractor

The extractor is a module of its own, `engine/src/extract/`. It reads the disc tree through the asset layer and the executable through the engine's EXE reader, and writes text files. It holds no state, makes no registry and needs no Lua state; the only names it shares with the content reader are the registry's key-name functions (the lights' keys and triggers, the Dance View's labels), so the writer and the reader cannot drift apart.

What the executable holds as tables (the charts, the file names, the scales, the announce cues, the move tables, the song lengths, the rule tables) is read directly. What the overlays build in code is computed by running the overlay's own code in a MIPS I interpreter, `engine/src/emu/`:

- `mips.[ch]`: the R3000A integer instruction set with the branch delay slot and unaligned loads and stores, and a coprocessor 2 in one of two models: a tagging model whose projected screen coordinates name their source vertex (so the packets the code builds carry recoverable world coordinates), and a geometry model with the battle's screen constants.
- `overlay.[ch]`: loads the executable at `0x80010000` and an overlay at its load address, and runs one of its functions to its return. Calls into the executable are stubbed (the primitive helpers write the packet's length and code, every other helper returns 0); leaving the overlay's code, an unknown instruction or the instruction budget is a fault.

| extractor | runs | writes |
|---|---|---|
| `extract_floor.c` | each stage overlay's setup and frame functions | the floor's tile grid, UVs and CLUT rows |
| `extract_dancer.c` | each dancer overlay's init on a blank character record, and its hand commands | the rig, the hand swaps, the node maps, the shadow lists, the blinks, the palette copies, the attack art |
| `extract_lights.c` | the stage setup's light-set calls (or, for a stage that sets none, its setup and one frame over the executable's default lights) | `[lights]`, `[lights_alt]` (a second set the setup takes when dancer slot 0 is the CPU) and the `[retarget]` sections |
| `extract_tables.c` | a site list of stage, name, address, count and element size | `[tables]`, read by scripts through `bust.stage.table(name)` |
| `extract_ui.c` | the front end's overlays per language, the option screen's page handlers for every state | `language-<l>/frontend.bdat` |

A stage's VRAM animation is not extracted: each animated stage's image copies are its behaviours, with the overlay's values read through disc descriptors.

### When the extractor runs

At startup the engine compares the root's `version.bdat` with `BUST_CONTENT_VERSION` (`engine/src/extract/extract.h`), which rises whenever the extractors' output changes. The content is extracted again when:

- the root or its `version.bdat` is missing, or states another version;
- the root's `edition.bdat` names another edition than the disc's;
- the language's directory is missing or of another version (only the language's part is extracted).

The first run of a new build therefore extracts once, and a small window says so while it runs (none under `--headless`). An asset pack carries a generated root as `content/<path>` entries; when its version matches, the engine unpacks those instead of extracting, so a pack alone starts without a disc tree. A pack-only setup whose content is another version's is used whole under its own version, and the log says the pack needs making again. A root read without the disc's boot file (a pack, a root on its own) takes the engine's region from its `edition.bdat`.

After the content is in place the engine checks it once: a pack of another version or layout, a root of another version, dancer files without a rig or stage files without a floor (a root made without the overlays) are each reported as a `DATA PROBLEM` line in the log and on screen. Packs and their tools: [running.md](running.md).

## The registries

The content is read once at startup into C structures, the registries. The battle, the renderer and the front end read the registries, never the files, and the hot paths call Lua only for the behaviour hooks ([scripting.md](scripting.md)). The load, in order:

1. The stage list and each stage's layers (the generated file, the hand-written one, a custom stage's `data`).
2. The custom stage slots, from every `custom_stages.lua`.
3. The song table (`music.bdat`; without it the engine's built-in PAL table).
4. The dancer list and each dancer's file, the custom dancers of `data/roster.bdat`, the glTF bodies they name.
5. The shared rule tables (`rules.bdat`, or `data/rules_default.bdat`).
6. The move table (`moves.bdat`, or the engine's default: every move id to the clip slot of its name).
7. The front end's language content (`language-<l>/frontend.bdat`).
8. The two Lua module views, `require("stage_modules")` and `require("character_modules")`: per stage its `[behaviour]` and `[module]` entries, per dancer its traits as tables. They exist only as these views; there are no such files.
9. The C modules' parameters and the dancers' traits read back from those views.
10. The resolution of each dancer's stage, the default rule rows and ladder for dancers and content that lack them, the names, the Dance View's defaults.

The translations load after the content; the menu files and the other engine data files are read the first time they are asked for and kept. A language change or an installed mod reloads the whole content: the language part is extracted when missing, the registries are read again and the Lua state is made anew.

A generated stage or dancer file that is missing or malformed leaves that stage or dancer out, with a message; the load goes on. An error in a hand-written data file (the engine's or a mod's) names the file and line and fails the content load. Missing data stops at most the round that needs it: [CONTENT.md](../../.claude/docs/engine/CONTENT.md) "Fallbacks" lists what each absence does.

## Stages

### Layers

A stage's data is read in up to three layers, lowest first:

1. the generated `stages/<code>.bdat`;
2. the hand-written `data/stages/<code>.bdat` (a mod's copy replacing the engine's);
3. a custom stage's own file, its definition's `data` (relative to the definitions file).

A key of a `key = values` section comes from the highest layer that has it, so a layer can change one key (`[floor] tim = -1`) and keep the rest. A table section and a repeated section come whole from the highest layer that has any. A light given in matrix form (`_dir`) in any layer wins over the euler form (`_e0`, `_e2`).

### The hand-written stage file

```
[stage]
world_div = 4                 # the small world's divisor
shadows = special             # all, none or special
markers = 9 0x800             # a data node whose points are the dancers' homes, and their scale

[behaviour]                   # repeated: one instance each, in file order
script = stages.example       # the Lua module
node = 4                      # every other key is the instance's self.params
seed = 1

[module]                      # one of the C modules
name = panorama
tex = 2 3
```

The stage traits read in C: `world_div`, `floor_sort`, `markers`, `shadows`, `camera` (`normal` or `special`: the camera director's special rules), `dview_cameras` (the Dance View's extra camera rows: first section, count), `needs_clear` (the clear flag the versus picker asks for), `versus` (listed in the versus picker) and `song` (a text title for the sound test row). The C modules are `panorama` (the horizon band's textures and geometry), `clear_fade` (the background clear colour blended through the three `[tables] clear_colours` with the score tier) and `clear_tier` (a clear colour from a tier on). A `[behaviour]`'s module and its hooks are [scripting.md](scripting.md).

Other sections a hand-written or custom layer may bring are those of the generated file and the VRAM animation's `[cycler]` (repeated) and `[texel_moves]`. Their meaning, stage part by stage part: [STAGES.md](../../.claude/docs/engine/STAGES.md).

### Custom stages

`custom_stages.lua` returns definitions by stage code. Every enabled mod's file is read, then the engine's; a code several define is the winning mod's. `$BUST_CUSTOM_STAGES` replaces them all.

- A disc stage's code replaces parts of that stage (a mesh, its behaviours).
- A new code with a disc `base` is a new slot after the disc's twelve: the base's generated content under the new code, with the definition's `data` over it.
- A definition without `base` is a stage of its own: everything from its package (a `.glb` or a Lua geometry function, images, a chart in its `data`, camera path sections, behaviours, music or the engine's generated `"@chart"` track, sounds).

The custom slots hold the engine's debug stage (code `DEBUG`, always defined) and eight more. A custom stage's `behaviours` entries replace the stage's `[behaviour]` list; when its `data` file has `[behaviour]` or `[module]` sections, those are the stage's list. Its parameters are plain values. Writing a stage of its own step by step: [modding.md](modding.md); every key: [STAGES.md](../../.claude/docs/engine/STAGES.md) "A stage of its own".

## Dancers

The disc's dancers keep the executable's ids 0 to 13 (the save block, the executable's tables and the XA channels are in that order); custom dancers take ids from 14, up to 64 in all. Loops run over the roster the content gives, not a fixed count.

A dancer's generated file holds what the disc defines: its files per costume, its scale, its rig and node maps, its hand swaps, shadow pieces, blinks and palette copies, its announce and voice cues, its attack art and its rule rows. Its hand-written `data/dancers/<code>.bdat` holds the traits the overlays and the executable apply in code:

- `[dancer]`: where it stands and couples (`stand.*`, `couple.*`), its special pose (`special.*`), its result shot (`result_shot.*`), the stage it dances on (`stage`), the dancer whose rule rows it uses (`rules`), props, locks and unlocks (`needs_unlock`, `sets_unlock`, `needs_clear`), its ending movie, camera shake, its select name and author (for a custom dancer), and more; each key's source address is a comment in the files.
- `[effect]`: the attack effect, `script = effects.<name>` and the effect's parameters.
- `[dangle]`, `[companion]`, `[spin]`: secondary motion, a second body, a spinning node.

**Custom dancers.** `data/roster.bdat` lists `[dancers: code base]`. A custom dancer is its base's generated definition under its own code, with the base's hand-written file and its own over it; its `name`, `select_name`, locks, `stage` and `rules` are its own alone. A base of `-` makes a dancer of its own, which names a glTF body (`model`, `unit`, `skinning`, `[clips]`) and should name a `stage`. The glTF path: [modding.md](modding.md) and [CONTENT.md](../../.claude/docs/engine/CONTENT.md) "glTF dancers".

**A dancer's stage** is the stage of its own code, else its `stage` key, else its base's; a dancer with none dances on the debug stage.

**Names** are never in the repository. A disc dancer's name comes from the executable's name table into its generated file; a custom dancer's from its own file, else its code; song titles from a mod's `data/names.bdat` or a custom stage's `song`, else the stage code.

## Rules

The battle's rules never read the executable at run time. The extractor writes the rule tables into `rules.bdat` and each dancer's file; the load reads them into a registry and a battle copies them.

| source | holds |
|---|---|
| `rules.bdat` | the shared tables: `[rules]` (gauge thresholds, matcher slot masks, combo reactions, the free section's dummy prompt), `[ladder]` (rows of dancer codes), `[signature]`, `[moves]` (the plain moves: their presses and worth), `[ratan]`, `[camera]` (the neutral pose, the director's timeline and cut rows) |
| `dancers/<code>.bdat` | `[rules]` (miss clips, attack clip and effect, win reaction, HUD name), `[moveset]` (12 chain moves, three tiers of four), `[free_lists]`, `[turn_lists]` |
| `data/dancers/<code>.bdat` | `rules = <code>`: use another dancer's rows |
| `data/rules_default.bdat` | the engine's own rule set: shared tables and a default `[moveset]`, for a root without `rules.bdat` and for dancers without rows |
| `data/ladder.bdat` | `[ladder]` rows of up to 12 codes, replacing the generated ladder (how a custom dancer enters the story) |

The matcher lists are derived from the move records when a file has a `[moveset]` but no lists, and every move of the default set is found from its own presses. Without any ladder, one row of the roster's first 12 dancers in id order is used. Table by table, with each table's address, kind and disc-less replacement: [RULES.md](../../.claude/docs/engine/RULES.md).

## Menus

Every list and settings page of the front end is a data file, `data/menus/<list>.bdat`, drawn by one list component ([MENUS.md](../../.claude/docs/engine/MENUS.md) "The list component").

```
[menu]
title = EXTRA

[row]
label = CHEATS
action = page
page = cheats

[row]
label = "QUICK PRACTICE"
action = script
script = mymod.quick_practice    # returns function(ctx) return "practice" end
available = not two_pads
```

- A list is a `[menu]` section (`title`, `back = false | TEXT`) and its `[row]` sections in order, each with `action`, `label`, `menu`, `page`, `available`, `visible`.
- Actions: `ladder`, `versus`, `practice`, `dance_view`, `option`, `menu` (the list named by `menu`), `page` (a settings page), `back`, `sound`, `game`, `saves`, `pc_settings`, `controls`, and `script`.
- A `script` row names a Lua module returning a function. It is called with a `ctx` holding `two_pads`, `any_cleared` and `has_rows(name)`, and answers with an action name or `{ menu = "<list>" }`.
- Conditions: `[not] two_pads`, `any_cleared`, `all_unlocked`, `disc_options` (the content holds the disc's option screen), `retroachievements` (the build has them), `network` (the build has netplay), `shaders` (the machine's renderer takes shader effects), `tells_bluetooth`, `bluetooth`, `has_rows <list>`. A row not available is dimmed and skipped; a row not visible is not listed.
- A list gets a BACK row only with `back = TEXT`; otherwise the bottom bar's button goes back.
- A settings page has `[header] label = TEXT` headings, `[row] label option choices` rows for a setting and its values, and `[row] label action` rows (`unlock_all`, `back`; `confirm = TITLE LINE LINE` asks NO / YES first).
- `data/menus/help.bdat` is `[help: screen row text]`, checked at build time against the help box.

The EXTRA list is where mods add rows; the main menu lists EXTRA only while it offers one. Around the menus, more data: `assets/art/<set>.bdat` names the archive entries of the front end's pictures per art set, `data/layout/<set>.bdat` places what the screens draw ([LAYOUT.md](../../.claude/docs/engine/LAYOUT.md)), `data/select_order.bdat` orders the selects by code.

## Languages

The engine runs the disc's five European languages; the language is a setting (SYSTEM's first row) and `--lang N` for one run. Its content has four parts:

| part | file | what |
|---|---|---|
| the disc's per-language content | `language-<l>/frontend.bdat`, `language-<l>/fonts/` | extracted per language: the fonts, the option pages' windows on that language's sheets |
| the engine's words | `data/text.bdat` | `[text: id text]`: every word the C draws, in English, by id |
| the disc's image words | `data/labels.bdat` | `[labels: id archive entry row u v w h text]`: the text each text-bearing picture shows, for a build without the art |
| translations | `lang/<l>.txt`, `lang/<l>_text.txt` | `KEY=TEXT` lines keyed by the English text: words (upper case, converted to the disc font's accent codes) and sentences (mixed case, kept as written) |

A missing translation shows the English. `lang/template.txt` and `template_text.txt` list every key; `--tr-dump FILE` writes the keys a run asked for and lacked. A sixth choice is Japanese text with the disc's English files. The disc's paths per language, the fonts' accents, the audio per language and how the label words were read: [LANGUAGES.md](../../.claude/docs/engine/LANGUAGES.md).
