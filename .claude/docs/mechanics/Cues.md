# Sound cues: which game event plays which cue

The battle's sounds are all `sfx_play` / `sfx_play_slot` calls with a **cue id** (`SfxEntry.cue`, 12-byte entries at `0x80087668`, see `.claude/docs/decomp/e_8002f628.md`). `sfx_play(cue, vol_l, vol_r, pitch)` (`0x80035204`) takes the first free voice slot of 0..19; `sfx_play_slot(slot, cue, ...)` (`0x80035060`) names the slot. Volumes and pitch `-1` mean the entry's defaults. Slot `0x17` is the announcer / reaction voice; slots `0x15` / `0x16` hold the ambience pair (cues `0xc` / `0xd`, hard left / hard right). Source of every row: the reconstructed C in `decomp/` (call sites listed). The engine plays all of them through `bust_cue_play` (`engine/src/game/cue.h`).

## Cues the battle plays

| event | call | slot | cue id | source |
|---|---|---|---|---|
| a reaction queued by the rules (combo effect, level-up voice, win/lose banner reactions) | `reaction_queue(id)` then `reaction_dispatch` | `0x17` | the queued id, released when `beat_counter % 4 == 2` (the third beat of the bar), one pending at a time (a new one replaces it) | `c_80022958_fx.c` (`0x8002613c`, `0x800261c4`); queue calls at `c_80022958_turn.c:171`, `c_80022958_moves.c:110` (`0x19`) |
| a combo of 3 or more on a chain step / heat | `sfx_play(0xf)` | any | `0x0f` | `c_80022958_turn.c:176`, `b_8001be08_turn.c:492` |
| a move was armed and missed | practice: `reaction_queue(0x15)` after `player_reset` (`0x800332b0`, armed flag `0x800`, every time); battle, the human: `reaction_queue(0x15)` when `rand() % 3 == 0` (`human_player_update`, `0x80022100`–`0x80022134`: armed flag `0x800` set, flag `0x80` clear); both released on the reaction slot | any / `0x17` | `0x15` | `.claude/docs/decomp/e_8002f628.md` (`turn_beat_handler`) |
| level up (combo > 6) | voice `sfx_play_slot(0x17, u16[0x80054fac + level*2])` then `sfx_play(0x20)` | `0x17` + any | table value, `0x20` | `e_8002f628_practice_mode.c:487-488` |
| pause | `sfx_play(0x23)` | any | `0x23` | `c_80022958_turn.c:730` |
| menu move / confirm | `sfx_play(0x1f)` / `sfx_play(0x24)` | any | `0x1f`, `0x24` | `c_80022958_turn.c:765,825,837` |
| the intro's start cue (player 0 only) / round banner reaction | `sfx_play(0x3000)`; `sfx_play_slot(0x17, 0x4c03)` in mode 0x16 | any / `0x17` | `0x3000`, `0x4c03` | `c_80022958_turn.c:290-292` |
| end of round: win/lose reaction | `sfx_play_slot(0x17, ahead ? 0x11 : 0x12)` | `0x17` | `0x11` ahead, `0x12` behind | `b_8001be08_dancer.c:120` |
| the win reaction of the dancer | `sfx_play_slot(0x17, u16[WIN_REACTION_TABLE + moveset*2])`; `0x10` for the other result | `0x17` | table value, `0x10` | `c_80022958_turn.c:362,385` |
| a special-move / signature voice | `sfx_play((rand() % 6 + 0x1707) & 0xffff)` | any | `0x1707..0x170c` | `c_80022958_moves.c:123` |
| result jingles | | | `0x4c00..0x4c02` | `.claude/docs/decomp/e_8002f628.md` |
| the human's score rose | none: the original has no score cue | | | |
| the dancer clips' voice events (clip event type 2) | `sfx_play(arg)` with the side hint `0x80087666` | any | clip event argument | `e_8002f628_dancer_anim.c:676` |

## The clip sound events

From the decompilation of `anim_tick` `0x800319c8` (event loop `0x80031af8`): a clip's events are 6-byte records `{u16 type, u16 frame, u16 arg}` ending with type 0: type 1 calls `char_event_a(cs, arg)` (the hand swaps), type 2 plays the cue `arg`, type `0x10` calls `char_event_b(cs, arg, the clip's timer)` (`0x8003922c`, table `0x8005947c`; not in play modes 3 and 4), anything else is a fatal error (`0x80050bd0(0x50, 0x136)`). An event fires when the clip time crosses its frame (`prev < frame <= time`, `prev` the time before this tick, 0 for a new clip). Type 2 is skipped while the player's flag `0x40` (`0x800687b6 + side * 0x14`, `PF_HOLD_CLIP`) is set outside the Dance View (mode 4); on stage type 1 (STRI) the cues `0x1105, 0x120b, 0x1404, 0x1505, 0x1809, 0x1906, 0x1a02, 0x1c04, 0x1d06` play `0x4100`, `0x1006, 0x1605, 0x1706` play `0x4101`, `0x120a, 0x130b` play `0x4102`; dancer 3 plays `0x1302` only when `rand() & 3` is 0; dancer 13 skips `0x1d03` in the Dance View; then `0x80087666 = side ? 1 : 0xffff` and `sfx_play(cue)`. Engine: `engine/tests/test_clip_cues.c`.

## Cue tables

Read from the disc (`engine/tests/test_sound_cues.c`). A SEDT bank archive holds `n = count/3` banks as three tables of `n` sub-entries: VAB headers `[0,n)`, VAB bodies `[n,2n)`, cue tables `[2n,3n)` (`sfx_bank_load_index`, `0x80034e08`). A cue table is `u32 count` then `count` records `{u16 cue, u16 params, u32 extra}`; record `i` belongs to VAB program `i`. `extra & 0x3fff` = default pitch = `note*128 + fine` (0x1e00 = note 60); params bits 6..12 = default volume (0x1ff0 -> 127). The clip is the VAG (`VagAtr+22`) of the program's tone (`VagAtr` at `tone_base + 32*(prog*16 + t)`) whose key range `[+6,+7]` holds the note; playback rate = `44100 * 2^((note - centre)/12 + fine/1536)` (centre = `VagAtr+4`; note 60 gives the rate `formats/Audio.md` derived).

Where the cues are (E locale):

| file | entry | cues |
|---|---|---|
| `DFS1\JOCYUS_E.DFS` | 0 (1 bank, 28 clips) | `0x00..0x25`: `0x0f` heat 1.0 s, `0x15` miss 1.5 s, `0x1f` menu tick 0.25 s, `0x20` level-up 2.1 s, `0x23` pause 1.2 s, `0x24` confirm 0.4 s, `0x10..0x1e` announcer lines 0.8-2.4 s, `0x00..0x04` one clip at five pitches (a scale) |
| `PLAYER1E\P_<DANCER>1.DFS` | the two SEDT entries (FRIE: 6, 7) | dancer voices, FRIE `0x1100..0x1106`, `0x2020 0x20f0 0x2021` |
| `STAGEE\ST_<STAGE>.DFS` | 1 (4..7 banks) | bank 0 only on stages 0, 1, 2, 10, 11: `0x4000 + stage * 0x100 + program` (HEAT `0x4000`, STRI `0x4100..02`, FRIE `0x4200..04`, KAPO `0x4a00..01`, ROBO `0x4b00..05`; players in `formats/Audio.md`); the other banks: `0x3000` (the start cue) each |
| `DFS1\PRACTI_E.DFS` | 1 | `0x4c00..0x4c03` (result jingles, round banner reaction) |
| `DFS1\MODESEL.DFS`, `OPTION.DFS` | 0 | `0x100..0x103` (menu sounds) |

The loader opens, in order: the announcer bank (boot), player 1's bank, the stage's banks, player 2's bank. The stage's banks are bank 0 plus one at random of the rest when the stage id is in mask `0xc07`, else one at random of all. In the frozen battle RAM the cue list (`0x80087668`, 58 entries) runs: announcer (38), player 1's dancer bank (7), the stage's bank 0 (5), the stage's random bank (1), player 2's dancer bank (7). `sfx_play_slot` takes the first entry with the cue, so the order matters only for cue ids two banks share. The engine registers them in that order and plays a cue from the first bank that has it, preferring the side's own banks.

## The stage's start line (cue `0x3000`)

Inferred from the banks' clips hashed against `tools/formats/audio_dedup.py` `SHARED_LABELS`: each picked bank of a stage's SEDT (entry 1) holds one announcer line, so the loader's `rand()` pick decides which line opens the round. ROBO's stage has banks 1..5 and FRIE's 1..6, each one line; some lines recur across stages (HIRO's, KERY's and KITY's banks carry a line also found on ROBO's and FRIE's stages), so a line heard on a stage is one of its own banks.

## Round intro

`dancer_intro_machine` (`0x80024530`) runs each tick before the first beat (`tick < bt[0]`), per player, with `pre = 2*bt[0] - bt[1]`: state 0 starts; 1 the idle clip (anim `0x6a`); 2 at `tick >= pre - 0x1db` the ready clip (anim `0x69`, plays once) and, for player 0 only, the stage's start cue `0x3000`; 3 the idle again when the ready clip ends; 4 at `tick >= pre + 5` the dance clip (anim 0, stretched over `bt[4] - bt[0]` ticks); 5 done. Checked on FRIE by `engine/tests/test_battle.c` (`test_intro`): the ready clip starts at `pre - 0x1db`, the cue plays once.

## Round end

Versus (modes 17 / 18) runs `end_machine` (`0x800248c4`, states 0..0x15): the leader gets the win reaction (slot `0x17`, `u16[0x80054f90 + moveset*2]`), the winner's clip is `0x8c + rand%3`, the other's `0x96 + rand%2`, a tie plays neither; state 1 plays cue `0x10` for the turn dancer, state 2 waits for the reaction voice to finish before the winner's clip and for `BG_FLAG_100` before the loser's; the round is decided when both clips have ended and 60 ticks have passed (state 4). States 0xa..0xf are the bonus finale (score >= 50000 and level >= 6), 0x14 / 0x15 the tie countdown.

The 1P battle (mode 13) runs `dancer_state_machine` (`0x8001fb10`): after the stream ends each dancer finishes its clip (in the real FRIE ending a bar later: the end states reach 1 at music clock 7166, 100 frames after the stream's end at 7066), the scores are compared and the active dancer (the human) plays cue `0x11` ahead or `0x12` behind on slot `0x17` (the announcer's "YOU WIN" / "YOU LOSE"; not the dancer's name call `0x80054f90`, which is versus's), both go to the idle `0x6a`; the active dancer's banner shows (`hud_name_banner` ahead, `hud_banner_b` behind) and once its line has finished (`0x8006849a`'s wait; 76 frames in the real ending, clock 7242) its result clip starts with `BG_FLAG_100` (the result shot) and the music's fade, and the other dancer reacts. Engine check: `engine/tests/test_battle.c` `test_ending_timing`.

The banner's name is a strip of the dancer's material page: `0x80054ed8` 5-byte entries `{u, v, material, palette row, width}`, 17 rows, material k = the texture file's entry k + 3 (the battle RAM's material descriptors against the pages' VRAM places) (read from the battle RAM's material descriptors against the pages' VRAM places).

## Mixer, dancer pose blend and dancer commands

The clip pose sampling and crossfade (`pose_sample` `0x80030c34`, `dancer_ctrl_tick`) and the command-move / two-part-move translation (`dancer_cmd`; tables `0x80055884`, `0x800558a8`, `0x80055940` / `0x80055948`) are in `.claude/docs/decomp/e_8002f628.md`. The port's mixer and pose blend are described in `.claude/docs/engine/`.

## Music fade

The XA driver's ramp, from `decomp/g_8003ca3c_start_music.c` (disassembly; the callers read from `decomp/b_8001be08_dancer.c` and `c_80022958_turn.c`).

| Address | What |
|---|---|
| `0x8003cc0c` | `xa_music_fade_start(frames)`: `fade_total = fade_left = frames`, sets flag 2 |
| `0x8003cc30` | `xa_music_tick`: while fading, `left = fade_left; fade_left = left - 1`; if `left == 0` the music halts (channel released, base volume restored), else the volume is `((fade_left * 0x1000 * base) / fade_total >> 12) & 0xff` |

Callers: `0x32` (50 ticks, `0x8001feec` in `dancer_state_machine`) when the turn dancer's end-of-round reaction starts (`chain_state` 1 -> 2); `0x50` (80 ticks, `0x8002054c` in `dancer_state_machine` and `0x8002518c` in `end_machine`) when the bonus finale's dance ends; `0x46` (70 ticks, `0x800252b4`) in versus's `end_machine` state `0x14`, after `fall(0x32, 0)`; `0x3c` (60 ticks, `0x80025a88`) from `pause_check`. The finale song is channel `0xe`, opened at volume `tempo_byte_saved * 0x9b / 0x7f`. A fade of N ticks gives N ramp levels (N-1 .. 0) and the halt on call N+1.

Engine: `game/music_fade.[ch]`, `engine/tests/test_music_fade.c`.

## The crowd ambience

From the decomp `c_80022958_fx.c`, `c_80022958_turn.c` and the clip's loop flags read from the disc. At the start of a round `ambience_init` (`0x8002673c`) starts two sounds, cue `0xc` on voice slot `0x15` with levels (7, 0) and cue `0xd` on slot `0x16` with (0, 7): hard left and hard right. Both cues are the announcer bank's (`DFS1/JOCYUS_E.DFS` entry 0) **clip 5** (17612 samples; rates 12375 and 11681 Hz), whose VAG blocks carry the loop flags: loop start at sample **308**, end-and-repeat flag 3 on the last block. One level (`ambience_cur`) is eased and written to both: `(level, 0)` to `0x15`, `(0, level)` to `0x16` (`fn_800353b0`). The fader (`ambience_update`, per tick): `rise` (mode 1) `level = (t << 12) / len * (target - from) / 0x1000 + from`, ending when `target <= cur`; `fall` (mode 2) `level = (0x1000 - (t << 12) / len) * (from - floor) / 0x1000 + floor` with floor 0, ending when `cur <= target`; `swell` (mode 0) rises to `target` over the first half of `len` ticks then falls back to `floor`. Triggers: on each turn-code edge (`0x8002171c`), `rise(0x14, 0x14)` when the turn's player leads on score, else `fall(0x14, 7)`; also `fall(0x32, 7)` at the 1P end (`0x8001fed4`, with the 50-tick music fade) and `fall(…, 7)` in `end_machine` (`0x80024db4`); intro state 0 `rise(6, 0x2d)`, state 2 (player 0, the ready clip) `fall(0x32, 0xf)`, state 4 `fall(0x32, 7)`; the leader's result reaction `swell(100, 0x55, 0x14)`; the continue countdown `fall(0x32, 0)`; the finale `fall(0x32, 0x14)` then `swell(0x50, 0x55, 7)` after the cheer.

The levels are raw numbers on a 0..127 scale (7 = about 5% of full); that this matches `fn_800353b0`'s scale is inferred. Engine: `game/ambience.[ch]`, `engine/tests/test_ambience.c`.

## A voice's volume

`sfx_play_slot` hands the cue's volume (its own, or the entry's default `(params >> 6) & 0x7f`, times the master scale) to libsnd's key-on (`voice_start` `0x800408a0`, which keeps the VAB's, the program's and the tone's attributes), and the key-on's volume step (`0x80043230`) multiplies in the bank's own layers: `vol x VabHdr.mvol (+0x18) x 0x3fff / 127^2`, then `x ProgAtr.mvol (+1) x VagAtr.vol (+2) / 127^2` (the divisions are magic multiplies, `0x82061029` and `0x040c2051`, then `>> 13`). Then the pans, each in turn: the tone's (`VagAtr +3`), the program's (`ProgAtr +4`) and the voice's own; a pan below 64 scales the right side by `pan / 63`, one above it the left by `(127 - pan) / 63` (magic `0x04104105`, `>> 5`). A sound effect's key-on (mode `0x21`) skips the square law the sequencer's voices take. On the PAL disc 4243 cues resolve to a tone: the product of the three bank layers over `127^3` is 0.787 at the median, 0.433 at the lowest and under 0.9 for 3601 of them (the dancers' banks 0.787, the stages' 0.906, `DFS1` 0.827); ten tones are panned hard (0 or 127), the rest centred. Engine: each cue carries the product (`format/audio.h` `bust_sound_cue.gain`) and the two pans, in the pack's cue lines too, and `format/sfx.c` applies them at the start and to a named slot's later volumes (`bust_sfx_slot_volume`: the attacks' fades, the ambience's levels); `tests/test_sfx_gain.c`.

## Per-stage master volume

Disasm `0x8003e420`, table `0x80054fc0`: the stage setup (`fn_800253d0` then `fn_8003557c(v, v)`, `v = u8[0x80054fc0 + stage_id]`) sets the SPU main volume to `v / 127` of full scale (`spu_main_volume` multiplies by `0x7fff / 127`; the game's own init is `0x7f`). The table is `0x50 0x50 0x1e 0x32 0x32 0x32 0x32 0x32 0x32 0x50 0x32 0x32` (stages 0..11), so stages 0, 1 and 9 are loudest (0.63), stage 2 (FRIE) is quietest (0.24) and the rest sit at 0.39. Inferred: the main volume scales the whole SPU mix, so it applies to the SFX, the ambience and the CD-XA music alike.

## The hit reactions' and the birds' cues

- **Cue `0x08` (the hand clap, `JOCYUS_E`):** a clip sound event (type 2) of the dancers' clips, the first move's (clip 1) at frame 58 among them; the SE TEST's value 8. 3668 samples at 11025 Hz, volume 127, bank gain 0.669.
- **Cue `0x0e` (the birds, `JOCYUS_E` VAG 7):** played by `fx_orbit_update` (`0x8001aa2c`), repeating while the orbit lives (`.claude/docs/mechanics/Effects.md` kind 1), and once a second by the continue countdown (`0x8001fb10` state `0x15`: `sfx_play(0xe)` when the timer is a multiple of 50).
- **Cues `0x09` / `0x0a` (the collapse, `JOCYUS_E` sound 3 = VAG 4, rates 12375 / 9271 Hz: `0x0a` is the same clip lower):** no call in the EXE plays them as literals; they are clip sound events (type 2) of every dancer's clips **71, 73 and 75** (the first halves of the two-part moves 200 / 201 / 202: `idx = (id + 0x38) & 0xff`), at frame 39 (71, 73) and 13..16 (75); 0x09 or 0x0a by dancer (HEAT, FRIE 0x09; STRI, HAM 0x0a). Clip 79 has one too. Checked headless (`engine/tests/test_collapse.c`): an attack forced to land (`PF_STEAL_PENDING` with the attacker's move set in `attack_param`, as `attack_promote` leaves it) on HEAT on FRIE's stage plays clip 75 (FRIE's 202), 73 (KERY's 201) or 71 (PINK's 200), and its event reaches `play_clip_cues` and the cue player: cue 0x09 resolves to the announcer bank (`JOCYUS_E` entry 0) sound 3 and plays 27 ticks (clip 75, frame 16) or 66 ticks (clips 71 / 73, frame 39) after the clip starts; the same for the CPU as the victim (its windup path, clip 75 at tick 698, heard at 725). No stage remaps 0x09 / 0x0a (`cue_remap` is stage type 1's only) and no dancer gates them (`cue_chance` is SYOW's 0x1302 only).

## Engine: the voices

The engine's mixer (`engine/src/app/mixer.[ch]`) plays the cues on 24 voices, the SPU's count. A cue with a slot replaces the voice on that slot; one without takes a free voice, else steals the oldest one-shot without a slot, else the oldest one-shot, else the oldest (a looping voice, the crowd's pair, is the last taken). A round-robin pointer over fewer voices could steal a clap just started or the crowd's loop. `tests/test_mixer.c` checks the steal order.

A clip's sound events on its last frame must still play: the playhead's sub-frame (`bust_battle_dancer_pose`) stops just short of the last key (57.9 against FRIE's cue `0x8` at frame 58 of clip 1) before the next clip starts, where the original's whole frames reach it (6 of 135 clip cues in a KAPO round, 5 of 101 on ROBO's stage). `scene.c actor_events` therefore plays a left (or wrapped) clip's sound events within one frame past where its playhead stopped (`--cue-debug` lists the cues played; 141 in the same KAPO round).
