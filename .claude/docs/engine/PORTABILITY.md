# Portability: the C core against the disc's content

The engine's design rule (`CONTENT.md`) is that the C holds no dancer-, stage- or disc-specific knowledge: content and quirks live in data files, scripts and art. This document records how far the C is from that rule and what the engine needs to run with another edition, with user-made content, or without the disc.

## The three questions

| question | state |
|---|---|
| Any of the three editions (PAL `SCES_013.13`, NTSC-U `SCUS_942.63`, Japanese `SLPS_012.32`) | Yes. A headless `--battle --frames 600` exits 0 on each disc tree. Edition differences are `game/region.[ch]` (detection, address maps, constants, the edition record); no inline edition branch is left outside it. |
| User-made content | Stages: custom stages up to `BUST_CUSTOM_SLOTS` 9 (the debug stage and eight); a stage with a disc `base` takes that stage's camera, banks and overlay, a stage of its own needs no disc (`STAGES.md`). Dancers: custom dancers up to a roster of 64, each a copy of a disc dancer with its own name, stage, moves and files, or a body and clips from a glTF, or a dancer of its own with no disc base (`CONTENT.md` "glTF dancers"); their sounds use the disc's formats. |
| Without this disc's data | The engine starts and does not play. With nothing at all the menus run on template screens and a game row says NO CHARACTERS LOADED!. A content root alone gives the roster and the rules, and a round reports the file it lacks. Playing needs the disc's meshes, clips, textures and music, or a pack made from it. |

## Traits instead of id tests

Behaviour that depends on a particular dancer or stage is a trait in `engine/scripts/data/`, read through `script/content.h` (`tests/test_content.c` checks them):

| behaviour | trait |
|---|---|
| a dancer's special-move voice | `[dancer] special_voice = 0x1707 6` |
| the signature dancers (the sets of the scoring table) | `[dancer] signature_row` (the EXE table's row) |
| a dancer's steal clip as the attacker | `[dancer] steal_clip` |
| the ladder's secret dancer taken for another | `[dancer] mirror_as = SYOW` |
| the ending movie | `[dancer] ending` |
| the announce cue naming a dancer as player 2; the loading page's name centres | `[dancer] announce_p2`, `loading_name_x` |
| the camera director's special stage; the Dance View's extra camera rows | `[stage] camera = special`, `dview_cameras = 7 10` |
| the selects' locks | `[dancer] needs_clear`, `[stage] needs_clear`, with the existing `needs_unlock` |
| the select slots, the versus cells and the versus stage order | `data/select_order.bdat`, by code |
| the panorama band's form | a form: `[module] band[] = 0xf0`, `bust.stage.pano_form(0, 4, 0x3ff)` |
| a stage's code, and the overlay's stage id | `bust_stage_code(id)` and the stage's `base` |
| the attract battle's dancer | the dancers open without a record (no random pick) |
| the pause's SKIP row | a flag, not a comparison of its label |

## The roster and the counts

- The roster is a list of up to `BUST_ROSTER_MAX` 64 dancers with a runtime count; custom dancers copy a base (`CONTENT.md` "The roster"). `BUST_ROSTER_DISC` 14 is the save block's and the EXE tables' count.
- Every dancer has a stage (`[dancer] stage`); a dancer id is never taken for a stage id (`bust_dancer_stage`, `bust_stage_dancer`).
- The rule layer is generated into the content (`rules.bdat`, the dancers' `[rules]` / `[moveset]` / lists; `RULES.md`); the battle and the camera director never read the EXE.
- The save block keeps the disc's 14 by id; the custom dancers' records are by code in `<slot>.roster`.
- A content root records its edition in `edition.bdat`; a root without the boot file sets the region from it.
- A missing or malformed dancer, stage or file stops at most its round (`CONTENT.md` "Fallbacks"); the front end has template screens for content without disc art.
- A stage script can hold the camera (`CONTENT.md` "Cameras").
- No dancer, stage or song name is in the repository. The disc's dancers' names come from the EXE's name table into the generated content; song titles are the disc's art, with text only from a local `data/names.bdat` (a mod; `tools/text/song_titles_ocr.py` reads them off the art) or the stage code (`CONTENT.md` "Names"). `tools/dev/check_names.py` checks it against the disc's own tables (the EXE's dancer names, the credit table, a names mod's strings with `--names`; every line ever added with `--history`), printing a hit by its source, index and hash, never the name; the game's title and the names that are ordinary words are allowed by hash.
- Limits: the disc's stages are ids 0..11 with `BUST_CUSTOM_SLOTS` 9 after them; a ladder row holds at most 12 rounds; the alternate chart is `stage + 12`.
- STAGE ORDER WEIGHTED orders the rows' dancers, custom ones included, and brings the custom stages into Story (`mechanics/Runs.md`). A custom dancer reuses a disc dancer's files, names others of the same format, or takes a glTF body; sounds are the disc's formats.

## The front end's art layout

The front end draws the disc's own pictures at the original's positions, so its C holds archive names, entry numbers and coordinates: `app/frontend_draw.c` (24 archive names; the select's `sel_row[10]`, `vs_names[10]`, `entry[14]`, `pic_entry[12]`, emblems, the versus grid of 2 x 7), `app/hud_art.c`, `app/art_font.c` (the label art's words and rectangles). These are the disc's art, not content rules. The art is found by code (`bust_fe_slot_art` and its kin), a dancer or stage without art is a name plate, the 1P list scrolls and the versus grid pages. The text of the label art is `LANGUAGES.md`.

- **Archives and entries.** Every front-end, option screen, Dance View, ASCII font, HUD sheet and window icon picture is read through the art set's `scripts/assets/art/<set>.bdat` (`intl.bdat`; `ja.bdat` holds the Japanese edition's differences and any key it lacks is read from `intl.bdat`; a mod's copy wins): `key = archive entry ...` (`script/page.c` `bust_art_entries`, `bust_art_archive`).
- **Coordinates.** The screens' positions and sizes (the menus, the selects, the versus grid, the lists, the bar, the HUD, the option pages, the Dance View, the practice, the loading page, the intros' positions, the template screens, the touch buttons; the Japanese layouts in `layout/ja.bdat`) are `scripts/data/layout/*.bdat`, with anchors to the frame's edges and a fit for frames narrower than 4:3 (`LAYOUT.md`). `art_font.c`'s windows are `assets/art/intl.bdat` `[font_header]` / `[font_row]`.
- **Still C:** the drawing itself, the glyph bitmaps and icon shapes, the intros' speeds. The dancers' HUD name plates come from the EXE's table `0x80054ed8` and the dancers' own files.
- **Check:** `scripts/auto/tour.lua` in capture mode (`--shot-frame`), a shot every 15 frames off the battle, is byte-identical between builds on the three discs for every frame two runs of one build draw alike (PAL to the first round's pause, NTSC-U and the Japanese disc to the option pages; later frames differ between two runs of the same build because the battle's and the pages' timing vary).

## Edition branches

The edition's record (`REGIONS.md` "The edition record": `bust_edition_get()`, `bust_art_ja()`) answers every edition test outside `region.[ch]`; only `region.[ch]` names an edition. The Japanese layouts (`frontend_draw.c` `sel_row_ja`, `vs_names_ja`, `menu_row_ja`, the option and Dance View address set in `extract_ui.c`) are the art set's tables ("The front end's art layout" above).

- The Japanese disc's file names are the edition record's `path_alias` table (`format/lang.c` holds none; they stay C because the disc is read through them before any content exists).
- The XA song tables are the content's `music.bdat`, read from the edition's EXE (`formats/Audio.md` "The engine's side"); `format/xa.c` keeps PAL's as the default before the content loads.

## Remaining ties in C

- **The engine's own words.** The text the C draws (the PC settings' rows, headings and values, the pause's and prompts' words, the saves, the template screens, the bar, the notices, the touch buttons, the HUD's SCORE) is `scripts/data/text.bdat`, by id (`bust_text`). The disc text's fallbacks (practice's words, PUSH START, DEMONSTRATION, the menu rows' words, the HUD banners' spellings) are `labels.bdat` rows (`bust_label_raw`). They are translated where they are drawn (`LANGUAGES.md`). Still in C by design: key and button names (`settings.c` `bust_key_name`, `bust_action_name`, the keycaps' START / SELECT), file names, and `main.c`'s `--battle` defaults (a dancer code, FRIE: the command line's, not the game's).
- **Light retargets** (`model/light.c`): the triggers are a small vocabulary (tier change, the tier-2 beat threshold, the flicker, the prop word); the extractor picks them per stage. The threshold is no constant: the extractor reads the immediate of KAPO's `slti v0, v0, 0xa1` (`0x801e2f88`, in the frame function `0x801e2f34`) into both tier-2 `[retarget]` records (`beat = 161`), and `kapo_sky.lua` takes the same immediate as its `early_beat` parameter (`data/stages/kapo.bdat`, `@imm(0x801e2f88)`).
- **Mesh limits** (`model/model.h`, `model/stage.c`): meshes over 128 nodes (a dancer) or 64 (a stage) are refused; 24 camera sections at most.
- **The extractors** (`extract/extract_*.c`, `content.c`) name stages and dancers in their site tables (`extract_lights.c`, `extract_tables.c`, `content.c` `id == 3`, `id == 1`, the `0xc07` mask): they read the disc. They go through `bust_ra` except the Japanese set in `extract_ui.c`.

## Running without the disc

The disc supplies five kinds of data; each has a user-supplied replacement path:

1. **Meshes and clips.** Dancers take a glTF (`CONTENT.md` "glTF dancers": the skin's joints as the rig, the animations into the 84 clip slots, checked against the disc FRIE through its own export). Stages take `.glb` (`CONTENT.md` "Custom stages").
2. **Textures and UI art.** PNG; mods replace textures in place at the same size.
3. **Music and sounds.** FLAC / WAV per stage for custom stages, a song file table for the menus' songs, and fallback sounds for the battle and the front end ("Music and sounds" below).
4. **The rule tables.** A content root carries them instead of the EXE (`RULES.md`); without them the engine's own default rule set plays (`RULES.md` "The engine's default rules").
5. **The overlays.** Stage behaviours read their parameters from the overlay through disc descriptors (`@imm`, `@u8`, ...); a stage without an overlay needs plain values, which custom stages use. Stages of their own need no disc at all, and the engine's debug stage is the fallback of every round (`STAGES.md`).

With 4 and 5 covered, a pack (`DISTRIBUTION.md`) plus a content root runs without the EXE; the disc-free build needs 1 to 3.

### Music and sounds

- The menus' songs: `engine/scripts/data/song_files.bdat` `[songs: song file]` maps a song number to a FLAC or WAV beside it, played when the XA song does not (`main.c` `play_song_file`). The engine ships the table empty; a mod brings its files and its copy. A song that plays from neither is not tried again until the screen's song changes.
- The battle's sounds: without the disc's announcer bank (`JOCYUS_<l>.DFS` entry 0) the battle takes `bust_announcer_fallback_bank` (`app/ui_sounds.c`): the cues of `data/sound_files.bdat` `[sounds: cue file volume]` (a mod's; 16-bit FLAC or WAVE, mixed to mono), then the engine's own tones for the non-voice cues the files leave out: `0x00..0x04` a scale, `0x0f` heat (a rising chord), `0x15` miss (two falling notes), `0x20` level up (an arpeggio), `0x23` pause, `0x1f` / `0x24` the menus' back and confirm, and jingles for the result lines `0x10` (the other result), `0x11` (ahead: a major arpeggio) and `0x12` (behind: a falling line). The other voice lines (`0x13..0x1e`, `0x21`) play only from files; the engine ships no recordings (`tests/test_ui_sounds.c`).
- The stages' own banks (the start line `0x3000`, a stage's effects) are the stage's: a stage of its own lists its files.
- The front end's sounds: without the disc's select bank the engine makes its own four (`app/ui_sounds.c`: `0x100` confirm, two rising notes; `0x101` move, a short tick; `0x102` the 1P select's curtain and `0x103` the versus select's shake, falling thumps), so the screens' cues sound unchanged (`tests/test_ui_sounds.c`).
- No replacement exists for the battle's sound banks (the stages' and dancers' VAB) or the announcer's voice lines, other than files a mod lists.

**A build without content** shows: the content-less title (OpenGroove in the Display face, no logos or movies), the menus over generated TV static with rect bars and pills, the 1P select with generated cards and the game's list and highlight, NO CHARACTERS LOADED! for every mode, a character without a stage kept in the roster (it dances on the debug stage, `STAGES.md`), and the loading page's names (`CONTENT.md` "Fallbacks").
