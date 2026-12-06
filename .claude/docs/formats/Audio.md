# Sound formats: sound banks and CD-XA music

The game's two sound families. Sound effects and voice cues live in VAB banks (SPU-ADPCM samples with a tone table) nested in `SEDT` archives inside the `DFS_` files; the songs are CD-XA ADPCM streams on the disc's five `XA/DANCEXA*.XA` files. This document covers the VAB to WAV conversion, the stage sound banks, the XA sector format, the ADPCM decoder, the song table and the stage to song mapping. The cue tables and who plays which cue are in `mechanics/Cues.md`; the containers are in `formats/Containers.md`.

## Sound banks (VAB / VAG)

### Sample rate from the tone table

The SPU-ADPCM body of a VAG carries no sample rate. The playback pitch lives in the VAB tone table as the per-VAG center note (`VagAtr+4`, with the fine tune at `+5`). `tools/formats/dfs_unpack.py` derives the WAV rate per VAG from it (`_vag_center_notes`, `_vag_rate`; `_write_wav` takes the rate as a parameter).

The PSX libspu reference is center note 60, fine 0 → pitch register `0x1000` (4096) → 44100 Hz:

```
rate = round(44100 * 2 ** ((60 - centerNote) / 12 - centerFine / (12 * 128)))
```

Sanity points: note 60 → 44100, note 72 → 22050, note 84 → 11025.

Measured data from the first `SEDT` / `pBAV` of `JOCYUS_E.DFS`: the VAB header has `nprog=38`, `nvag=28`, master volume 127. The tone table is `VagAtr[nprog*16]`, 32 bytes each, at `pBAV + 32 + 128*16`; `VagAtr+22` is the vag index (1-based), `+4` the center note. `centerFine` is 0 for all of its VAGs. The center notes vary 76–85, so the rate must be read per VAG:

| vag | center | rate | vag | center | rate |
|----:|-------:|-----:|----:|-------:|-----:|
| 01 | 76 | 17501 | 09–23,26,27 | 77 | 16519 |
| 02 | 79 | 14717 | 24,28 | 83 | 11681 |
| 03 | 84 | 11025 | 25 | 85 | 10406 |
| 04,06,07,08 | 82 | 12375 | 05 | 83 | 11681 |

### Split VH / VB

All `SEDT` VABs on the disc are split VH / VB: the `pBAV` sub-resource is the header only (programs, tones and the 256-entry VAG size table), and the SPU-ADPCM waveform body lives in a separate, signature-less `SEDT` sub later in the table. The k-th `pBAV` pairs with the body sub whose byte length equals that header's VAG size-table sum (exact on all stages; `dfs_unpack.vab_body_size`, `extract_vab(..., body=off)`). Character and sound DFS files have one bank whose VB is contiguous with its VH; multi-bank stage `SEDT`s need the size pairing.

### The stage's sound bank

The stage's bank is `STAGEE/ST_<CODE>.DFS` entry 1, a `SEDT` of 4 to 7 banks (12–21 subs: VAB heads, bodies, small trailing tables); `ST_FRIE.DFS` has seven. Only VAB #0 holds more than one VAG (`nprog=5, nvag=2`; the two VAGs are 1.61 s at 11025 Hz and 1.30 s at 12375 Hz). VABs #1..#6 hold one VAG each (2.2–2.9 s apiece). Every bank other than a stage's own bank 0 is the start cue `0x3000` alone; stages outside the mask have no bank 0 of their own.

VAB #0 of `ST_FRIE.DFS` entry 1 sub 0 (`ps=5, ts=5, vs=2`, master volume 127) is five programs with one tone each:

| program | VAG | centre note | tone vol |
|---|---|---|---|
| 0 | 2 | 82 | 110 |
| 1 | 2 | 87 | 110 |
| 2 | 1 | 84 | 85 |
| 3 | 1 | 89 | 95 |
| 4 | 1 | 94 | 105 |

All five tones span key range 0–127, pan 64, ADSR `0x80ff` / `0x1fc0`. Each VAG is a pitch ladder in steps of 5 semitones (VAG 2: two steps; VAG 1: three steps with the volume rising 85 → 95 → 105). The trailing table beside it (`SEDT` sub 14: `u32 count = 5` + 5 × 8 bytes `{prog, 0x42, 0x1ff0, 0x1e, …}`) is per program; the single-program banks (subs 15–20) carry `{0, 0x30, 0x1ff0, 0x1e, …}`.

Bank 0 is the stage's own effect sounds, not score or miss sounds. A stage bank holds a bank 0 only when the stage id is in the loader's mask `0xc07` (`mechanics/Cues.md`); its cue ids are `0x4000 + stage id * 0x100 + program`. Read from the cue tables of all twelve `STAGEE/ST_*.DFS` banks and a scan of the stage overlays for the ids:

| stage (id) | bank 0 cues | played by |
|---|---|---|
| HEAT (0) | `0x4000` | the lit video-wall tile, `sfx(0x14, 0x4000)` at `0x801e22ac` (`decomp/overlay_stages.md`) |
| STRI (1) | `0x4100..0x4102` | the EXE's clip voice events remapped on stage type 1 (`dancer_ctrl_tick`, `mechanics/Cues.md`) |
| FRIE (2) | `0x4200..0x4204` (the five-program VAB above) | the wind show: prop 6's take-off `0x4200` / `0x4201` (`0x801e2a30` / `0x801e2a40`), the progress cues `{0x4204, 0x4203, 0x4202}` (`0x801e4a30`) |
| KAPO (10) | `0x4a00`, `0x4a01` | the panels' swing (`0x801e2d98`; only `0x4a00` is ever passed) |
| ROBO (11) | `0x4b00..0x4b05` | the robot's steps `0x4b02 + rand() % 3` and bursts `0x4b00 + rand() % 2` (table `0x801e5c1c`); `0x4b05` is never played |

The sound code is in the EXE: `sfx_play` `0x80035204` and `sfx_play_slot` `0x80035060` with the 12-byte `SfxEntry` table at `0x80087668` (`decomp/e_8002f628.md`, `mechanics/Cues.md` "Cue tables"). The battle has no score sound (`mechanics/Cues.md`); a miss is the announcer bank's cue `0x15` (`DFS1/JOCYUS_E.DFS`).

## CD-XA music

Decoder `engine/src/format/xa.c`, reader `engine/src/format/music.c`.

### Raw sectors are required

The ISO's 2048-byte logical sector keeps only the first 16 of the 18 sound groups of an XA sector (2304 of the 2324 form-2 bytes plus the subheader are in the raw 2352-byte sector of the `.bin`). An engine that decodes the logical sectors and plays the 16 groups per sector back to back drops 2/18 of the audio and shortens each sector from 18 groups (53.33 ms at 37 800 Hz) to 16 (47.4 ms): every song plays 18/16 = 1.125× too fast (about two semitones sharp) and 2/18 of the content is missing.

Measure: for each of the 12 stages, the onset envelope of the song (`song = stage id`) is autocorrelated at the chart's own tempo scaled by a factor `r` (at the beat, 2-beat and bar levels), and the `r` that maximises it is taken.

| decode | `r` for stages 0–11 |
|---|---|
| logical (16 groups) | 1.122 – 1.132, mean 1.125 |
| raw (18 groups) | 0.998 – 1.002 (Python probe); `engine/tests/test_tempo_oracle.c` gets 0.990 – 0.994 (the 256-sample hop's lag rounding), asserted within ±0.02 |

So with the raw sectors the music's beat is the chart's M/N tempo, and a tick is the PAL vblank, 20.1018 ms (49.7468 Hz); the autocorrelation resolves `r` to about 0.5 %, which is the size of the difference from 20 ms. A beat-grid fit over whole songs settles the tick (`mechanics/Timing.md` "The tick rate").

`tools/formats/xa_raw_extract.py "<disc>.bin" --out <dir>/XA` reads the ISO9660 directory out of the `.bin` and writes each `DANCEXA*.XA` as 2352-byte sectors (the raw file is `sectors × 2352` bytes: 54 698 112 for XA1). `engine/src/format/music.c` sniffs the sync pattern and decodes all 18 groups with `bust_xa_decode_sector` (history carried across the channel's sectors). The XA music is decoded by the CD-ROM controller, which plays all 18 groups of each raw sector.

### What the disc holds

| Path | Size | ISO LBA | Sectors |
|---|---|---|---|
| `XA/DANCEXA1.XA` | 47,628,288 | 47727 | 23256 |
| `XA/DANCEXA2.XA` | 52,936,704 | 70983 | 25848 |
| `XA/DANCEXA3.XA` | 46,792,704 | 96831 | 22848 |
| `XA/DANCEXA4.XA` | 51,314,688 | 119679 | 25056 |
| `XA/DANCEXA5.XA` | 39,092,224 | 144735 | 19088 |

The EXE names them at `0x80014cc0` as a 20-byte-stride table of NUL-padded paths, in reverse order:

```
0x80014cc0  "\XA\DANCEXA5.XA;1"
0x80014cd4  "\XA\DANCEXA4.XA;1"
0x80014ce8  "\XA\DANCEXA3.XA;1"
0x80014cfc  "\XA\DANCEXA2.XA;1"
0x80014d10  "\XA\DANCEXA1.XA;1"
```

A pointer table to those five strings sits at `0x80059c2c` (the entries are `0x80014d10`, `0x80014cfc`, `0x80014ce8`, `0x80014cd4`, `0x80014cc0`). The 40 words at `0x80059c40` are the song table.

### Sector layout

The disc is a single MODE2/2352 track (`Bust a Groove.cue`). Every sector is 2352 bytes:

```
+0x000  sync (12 B: 00 + 10×FF + 00)
+0x00C  MM SS FF mode (the mode byte is 2)
+0x010  XA subheader (4 bytes, stored twice)
+0x018  18 sound groups × 128 B = 2304 B
+0x918  padding (20 B)
+0x92C  EDC (4 B)
```

The subheader carries the stream identity and the format flags: `file_no | ch_no | submode | coding_info`, duplicated. `submode` bit 2 (0x04) = audio, bit 5 (0x20) = Form 2. `coding_info` bit 0 = stereo, bits 2–3 = the sample rate (00 = 37.8 kHz, 01 = 18.9 kHz), bits 4–5 = bits per sample (00 = 4-bit, 01 = 8-bit), bit 6 = emphasis.

The music track occupies physical sectors 47727 … 163822 (116096 sectors: 102014 audio sectors, 14082 non-audio). Its subheaders are `file=1`, `coding_info=0x01` (stereo, 37.8 kHz, 4-bit), `submode=0x64` (real-time + Form 2 + audio; `0xE4` with the end-of-file bit on each channel's last audio sector). The non-audio sectors have submode `0x00` (`0x80` on a file's last sector), coding 0 and channel 0.

The ISO's 2048-byte logical sector k holds the first 2048 bytes of the physical sector's 2304-byte payload, that is the first 16 of its 18 sound groups (byte-exact against the disc dump's `XA/*.XA`). The decode of those 2048 bytes reproduces the decode of the physical sector's first sixteen groups to the sample; the two dropped groups are the sector's tail.

### Interleave channels

Each file carries eight interleave channels in rotation: sector k holds channel k mod 8, and the rotation is continuous across the whole track (ch 0, 1, … 7, 0, …), so the five `.XA` files are consecutive ranges of the same rotation and a channel's stream runs straight through the file boundaries (the waveform is continuous across the XA1 → XA2 boundary for every channel). The rotation does not shift at a gap: a gap is a sector of the rotation like any other (holds for every audio sector of all five files; 20993 of 20993 in XA1).

The ISO's logical sector has no subheader, so padding must be recognised from the sector's contents. A padding sector's groups hold a constant parameter and no data (all 112 data bytes per group are zero); the zero-data test is exact (it skips 243–472 sectors per file). The 2×2 parameter duplication is not a padding test: on XA1, 16 audio sectors have a group whose copies disagree; the non-audio sectors' bytes are not sound parameters at all.

A channel runs from its first non-padding sector (sector 0 or 1 of the file) to about the end of the file's region; the zero-data sectors mostly form one run at a channel's end (for example XA1 channel 0: 50 sectors at 2538); a few channels also hold short runs inside the song or a single one at its start. So a channel is one song starting at its first non-padding sector, and there is no playlist. A channel's audio sectors end 0–5 s after the song table's length (XA5: 124.1 s for all eight); the table's lengths are 32–166 s. The table is the song's own length, and the engine stops there (`bust_music_duration`). After its last audio sector a channel's slots are non-audio sectors up to the file's end. Those sectors lack the subheader's audio bit (submode bit 2, byte `0x12` of a raw sector) and many hold data: 14082 over the five files, none before a song's last audio sector, a median of 15.8 s a channel and 136.7 s on the 32 s song's. Counted by the bit, a channel's sound ends between 0.9 s before and 6.6 s after the table's length (median 0.2 s). The engine's raw reader takes a sector as sound only with the bit (`format/music.c` `keep_sector`).

### CD-XA ADPCM (level B, 4-bit, stereo)

The 128-byte sound group:

```
+0x00  16 sound-parameter bytes
+0x10  112 bytes of 4-bit sample nibbles
```

The parameter area holds 8 live parameters in bytes 4–11 (P0..P7, one per unit); bytes 0–3 and 12–15 are copies of 4–7 and 8–11 that the hardware never reads. On `DANCEXA1.XA` the copies disagree with the live bytes on 16 audio sectors, from sector 14 517 on. A parameter byte is `(filter << 4) | range`, with `filter` 0–3 (high nibble) and `range` 0–12 (low nibble; the reserved 13–15 act as 9). A filter nibble of 4 (29 units of XA1, 0.001 %, from sector 14 568; none in the other files) is masked to 0 (`& 3`); ffmpeg applies a fifth filter there, and these units are the only remaining difference from ffmpeg (inferred: the console masks). With bytes 4–11, songs 0, 5 and 30 and the opening's sound hash identically to ffmpeg's decode (`engine/tests/test_xa.c`).

The 112 data bytes are 28 lines of 4 bytes. In a line, byte p holds unit 2p in its low nibble and unit 2p+1 in its high nibble; unit u reads byte `u >> 1` of each line.

Decoding a nibble:

```
shifted = (sign_extend(nibble, 4) << 12) >> range
value   = shifted + ((k0[filter] * prev1 + k1[filter] * prev2 + 32) >> 6)
```

The coefficient pairs are over 64: k0 = {0, 60, 115, 98}, k1 = {0, 0, −52, −55}. The predictor rounds (`+ 32` before the shift), as ffmpeg's `adpcm_xa`, mednafen and psx-spx do: all 403200 samples of the first 800 raw sectors of `DANCEXA5.XA` channel 0 match `ffmpeg -f psxstr`. The value is clipped to 16 bits and the clipped value is both the output and the predictor history. The history is per channel and continues across groups and sectors: a fresh history at every group boundary is 4–6× less continuous than a carried one (measured on the real sectors).

A group holds 8 sound units of 28 samples each. Even units (0, 2, 4, 6) are the left channel, odd units (1, 3, 5, 7) the right; each channel's 28 samples are consecutive, and the next unit continues the same channel's stream. One group therefore yields 112 stereo frames.

The drive resamples 37.8 kHz to 44.1 kHz with a 25-point zigzag filter, and the SPU's CD-input path does it in hardware; a software port has to resample or run its mixer at 37.8 kHz. `fcn.8003d6a0` is the libspu SPU → RAM DMA (`0x1F8010C0..C8` are DMA4 registers), not the XA path. `fcn.8003d9c4` is libspu's RAM → SPU-RAM transfer, called by `SpuWrite` `0x80044b90`, which clamps a transfer to `0x7eff0` bytes. `0x80048c9c` is libcd's `CdReadSync` (called from `cd_load_file_sync` `0x8001e65c` and `cd_read_poll` `0x8001e718`), beside `0x80049480` in the file read; the 512/585-word choice at `0x80048bcc` is inferred to be libcd's data-read size.

### The song table

The 40 words at `0x80059c40` are the duration of each song, in seconds:

```
0x80059c40  134 130 145 115 122 149 141 146 151 150
            166 129 124 149  32 147 132 127 145 114
            122 149 141 148 158 149 164 129 124 124
            124 124 124 124 124 124 124 124 124 124
```

There are 40 songs and 5 files × 8 interleave channels = 40 streams, so the table has one entry per stream:

```
song i  ->  file i / 8,  interleave channel i % 8
```

The music's span inside each (file, channel) stream matches the table's value within about a second for most songs (at a −80 dB peak threshold the span is 0.6 s longer than the table on average, up to 5.2 s longer, at most 0.9 s shorter). The EXE's own code agrees: `CdlSetfilter` is issued with the parameter `t & 7`, the track index within its group of eight, which selects the interleave channel. The value 32 at index 14 is a genuinely short song (XA2's channel 6 holds 676 sectors, about 36 s of data, against 120–155 s for the others), not a sentinel. Twelve tracks are all exactly 124.0 s (file 4 channels 4–7 and file 5 channels 0–7): none are byte-identical, and their first 20 seconds correlate at 0.81–0.87 with each other, so they are inferred to be variants of one arrangement.

### Stage to song mapping

The stage id is the music channel. `0x80021954` reads the stage id and passes it straight to the music opener `0x8003c8d4` (with +16 for the "alternate song" flag at `0x800615d4`). The channel names the XA file (`channel >> 3`) and the interleave class inside it (`channel & 7`). The stage ids are the chart stage ids, and the id is the index into the stage file-name table (`0x80059a50`: HEAT, STRI, FRIE, HAM, KERY, SYOW, PINK, KITY, HIRO, GAS, KAPO, ROBO): HEAT is 0, ROBO is 11. The loader indexes the table with the id directly and the RAM's stage struct holds 2 for FRIE (`mechanics/Timing.md` "The stage id order"). So the stage's song is fixed by the stage:

| stage | chart id | music channel | XA file / class | song's length |
|---|---|---|---|---|
| HEAT | 0 | 0 | XA1 / 0 | 134 s |
| STRI | 1 | 1 | XA1 / 1 | 130 s |
| FRIE | 2 | 2 | XA1 / 2 | 145 s |
| HAM | 3 | 3 | XA1 / 3 | 115 s |
| KERY | 4 | 4 | XA1 / 4 | 122 s |
| SYOW | 5 | 5 | XA1 / 5 | 149 s |
| PINK | 6 | 6 | XA1 / 6 | 141 s |
| KITY | 7 | 7 | XA1 / 7 | 146 s |
| HIRO | 8 | 8 | XA2 / 0 | 151 s |
| GAS | 9 | 9 | XA2 / 1 | 150 s |
| KAPO | 10 | 10 | XA2 / 2 | 166 s |
| ROBO | 11 | 11 | XA2 / 3 | 129 s |

The instrumental songs are channels `stage + 16` = 16..27, in XA3 and XA4 0..3 (`0x80021984`). Channels 12..15 are not stage songs; 14 is the bonus finale's track.

The table at `0x80054ce8` is the opponent ladder: the byte `[row*12 + cursor]` is the next opponent's dancer id, which is also the stage id and therefore the song (`chart_move_build` `0x8001f5b4` stores it to `moveset_index[opponent]` and `stage_id`). It is in `mechanics/Prompts.md` (names in `mechanics/Runs.md`) and in the engine's `bust_chart_table`.

A second id space: `0x80059bd0` holds 14 dancers × 2 u16 announcer cue ids (`0x2000 | dancer << 4 | variant`) played by `loading_screen_step` (`0x8003c1c8` P1, `0x8003c2a8` P2) through `sfx_play`. They are sound-cue ids, not music channels or song-select ids.

The song titles are not strings on the disc. They are pictures in `OPTION.DFS` entries 9..13 (the BGM TEST's labels; `.claude/docs/engine/CONTENT.md` "Names"). The fourteen identically-sized 8bpp TIMs (164 × 124) in `SELECT_E.BPE` entries 21–34 are the dancers' logos, not titles.

### The engine's side

`engine/src/format/xa.h` / `xa.c` hold the decoder:

- `bust_xa_decode_sector()` decodes a raw 2352-byte sector, with the history carried across sectors of the same interleave channel.
- `bust_xa_decode_logical()` decodes a ripped 2048-byte logical sector, with the history restarted (the two missing groups make a carried history wrong).
- `bust_xa_songs[]` is the 40-entry song table built in, used until the content loads. The content's `music.bdat` is the edition's own table read from its EXE (`extract/extract.c` `bust_content_read_songs` writes it, `script/content.c` reads it: `0x80059c40` translated once at its start, the edition record's `xa_songs` words: 40 on PAL and NTSC-U, 32 on the Japanese disc, whose table at `0x800553f4` outruns the PAL address map's range), installed by `bust_xa_set_songs`. `tests/test_region.c` checks it on the Japanese disc; the generated tables of the three discs match, NTSC-U's equals PAL's.

`engine/tests/test_xa.c` validates the decoder against the disc: the subheader's format, that the decode does not clip, that the waveform is continuous at the unit, group and sector boundaries, that the channels correlate, and that the song table's shape matches the stream layout.

### Exporting the songs

`engine/src/app/audio_export.c` (`--xa-export DIR`) decodes every channel of the five `DANCEXA<n>.XA` files (raw sectors) and writes `DIR/music/songNN.wav` (stereo 16-bit, 37,800 Hz) for the song table's 40 songs plus `DIR/music/manifest.txt`. `tools/formats/export_audio.py ENGINE DISC OUTDIR` runs it and also writes each STR movie's soundtrack to `OUTDIR/movies/NAME.wav`. The repo's shared audio directory is `proprietary/re/_shared/audio` (git-ignored; the files are never committed). All 5 × 8 channels decode to exactly one track each, with the sound lasting the table's duration to within a second (song 0 is 135.3 s of sound against 134 in the table; all 40 are in the manifest); the channels hold nothing else. The high sector counts that `ch_no` shows for channel 0 of the first four files are non-audio sectors (submode `0x00`, coding 0) tagged channel 0, not extra tracks.

## Sources

- Sony Computer Entertainment, *File Formats* Developer Reference (Nov 1998), ch. 1 "XA: CD-ROM Voice Data": <https://psx.arthus.net/sdk/Psy-Q/DOCS/Devrefs/Filefrmt.pdf>
- Jac Goudsmit (Codim), "XA ADPCM documentation" (Green Book / CD-i spec): <http://psx.arthus.net/code/XA/XA%20ADPCM%20documentation.txt>
- Andrew Altimit, *Legend of Legaia RE*, XA-ADPCM (bit-exact decoder, sector map, demuxing): <https://andrewaltimit.github.io/legend-of-legaia-re/formats/xa.html>
- problemkaputt.de PSXSPX, "CDROM XA Audio ADPCM Compression" and "CDROM XA Subheader, File, Channel, Interleave": <https://problemkaputt.de/psxspx-cdrom-xa-audio-adpcm-compression.htm> and <https://problemkaputt.de/psxspx-cdrom-xa-subheader-file-channel-interleave.htm>
