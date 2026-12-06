# STR movies (`STR/*.STR`)

The disc's twelve movies: `OPENING.STR` and eleven `<DANCER>_END.STR` endings (`CAPO`, `FRIE`, `GAS`, `HAM`, `HEAT`, `HIRO`, `KELY`, `KITY`, `PINK`, `SOTY`, `STRI`). Reconstructed in `engine/src/format/{str,mdec}.[ch]` and played by `engine/src/app/fmv.[ch]` (`--fmv NAME`).

## Reading the file: raw sectors only

The movies interleave video and audio sectors, so like the music they must be read as RAW 2352-byte Mode 2 sectors from the `.bin`; the ISO's 2048-byte view of the same file drops the subheader and part of the audio. `tools/formats/xa_raw_extract.py "<disc>.bin" --out DIR/STR --subdir STR --prefix ""` writes them (git-ignored `proprietary/` only; never commit a movie). The sector counts: OPENING 6048, the endings 3184–3536 each.

| sector | |
|---|---|
| `+0` | 12 sync bytes |
| `+12` | 4 header: minute, second, frame, mode (2) |
| `+16` | 8 subheader: file, channel, submode, coding, repeated |
| `+24` | the data: 2048 bytes in a video (Form 1) sector, 2324 in an audio (Form 2) sector |

Submode `0x48` (`0xC8` on the movie's last video sector) marks video, `0x64` (`0xE4` on the last audio sector) marks audio; a few sectors have submode 0. Every movie has one XA audio track, channel 1, coding byte `0x01`: stereo, 4-bit, 37,800 Hz (coding bit 2 would select 18,900 Hz). It decodes with `engine/src/format/xa.c` (`bust_xa_decode_sector`, the bit-exact decoder). A movie runs at double CD speed: **150 sectors a second**, and the sector a frame starts in is its time (OPENING 40.3 s, the endings 21–24 s).

## A video sector

The data starts with a 32-byte chunk header and carries up to 2016 bytes of the frame's bitstream:

| offset | | |
|---|---|---|
| `+0x00` | u16 | `0x0160` |
| `+0x02` | u16 | `0x8001` (video) |
| `+0x04` | u16 | chunk number in the frame |
| `+0x06` | u16 | number of chunks in the frame (9 in the first frames; varies with the picture) |
| `+0x08` | u32 | frame number (from 1, consecutive) |
| `+0x0c` | u32 | demuxed size: the frame's bitstream length in bytes |
| `+0x10` | u16, u16 | width, height: 320 × 240 in every movie |
| `+0x14` | 8 bytes | the bitstream header (below) |
| `+0x1c` | u32 | 0 |
| `+0x20` | bytes | the payload (2016 bytes) |

A frame is the chunks' payloads in order, cut to the demuxed size. Its first eight bytes are the **bitstream header**: u16 word count, u16 `0x3800`, u16 qscale (1–12 across the movies), u16 version (**2** in every movie of the PAL disc, **3** in NTSC-U's logo, below; version 3 codes the DC differently). The frame counts are 318–353 per ending and 604 for the opening, all consecutive.

## The bitstream: MDEC version 2

16-bit little-endian words, bits taken from the top of each word. A frame is 20 × 15 macroblocks of 16 × 16 pixels, **stored column by column** (down each column, then the next column). A macroblock is six blocks in the order Cr, Cb, Y top-left, Y top-right, Y bottom-left, Y bottom-right. A block is a 10-bit signed DC value, then (run, level) AC codes, then the end-of-block code `10`. The codes are the **MPEG-1 intra AC table**: 111 variable-length codes, each followed by a sign bit; `000001` is an escape followed by a 6-bit run and a signed 10-bit level. The table in `mdec.c` equals jpsxdec's `AC_VARIABLE_LENGTH_CODES_MPEG1` code for code (111 of 111, compared mechanically). The coefficients follow the usual zig-zag scan.

The arithmetic (the hardware's, as jpsxdec's integer decoder reproduces it):

| step | |
|---|---|
| DC | `dc * quant[0]` |
| AC | `(level * quant[k] * qscale + 4) >> 3` (arithmetic shift, floor) |
| quant | the PS1 MDEC's intra matrix (MPEG-1's default with entry 0 = 2; MPEG-1 has 8): 2 16 19 22 26 27 29 34 / 16 16 22 24 27 29 34 37 / … / 27 29 35 38 46 56 69 83 |
| IDCT | two passes of a fixed 8×8 cosine matrix (23170, 32138, 30273, 27245, …), 64-bit sums; each result `round(sum / 2^32)`, clamped to −128..127 |
| colour | `Y + 128`, plus `1.402 Cr`; `−0.3437 Cb − 0.7143 Cr`; `1.772 Cb`, in 16-bit fixed point with the constants 91893, 22525, 46812, 116224; the chroma is doubled in both directions with no filtering |

The cosine matrix and the colour constants are jpsxdec's (they reproduce a MAME-style MDEC); the real chip's output is not exactly known (jpsxdec says so), so "bit-exact to the hardware" is not claimed: it is the best-known emulation.

**The streams are the shortest for their coefficients.** In all 4269 frames of the PAL disc's twelve movies every (run, level) the table holds is coded with the table's code and only the others with the escape, no level is zero, and after the last block come the ten bits `0111111111` (the MDEC's end code) and zeros to the demuxed size; the chunks' bytes past the demuxed size are zeros. A frame is therefore given back exactly by its blocks' coefficients, which the pack's frame coder rests on (`.claude/docs/engine/DISTRIBUTION.md` "Sectors, the songs' sound and the movies' frames"; `engine/tests/test_mdcodec.c` checks every frame).

## Version 3

NTSC-U's `STR/989STUDI.STR` (a logo movie, 80 frames of 320 x 240) is version 3: the PAL disc has no such movie. It differs from version 2 only in the DC. In place of the 10-bit DC, each block starts with an MPEG-1 DC size code, then `size` bits of difference: a clear top bit means negative, value − 2^size + 1.
- **Luminance codes** (the Y blocks): 100 = 0, 00 = 1, 01 = 2, 101 = 3, 110 = 4, 1110 = 5, 11110 = 6, 111110 = 7, 1111110 = 8.
- **Chrominance codes** (Cr, Cb): 00 = 0, 01 = 1, 10 = 2, 110 = 3, 1110 = 4, 11110 = 5, 111110 = 6, 1111110 = 7, 11111110 = 8.
- **The running sums:** Cr, Cb and Y each keep their own sum of differences, from 0 at the frame's start; the four Y blocks of a macroblock share one. The block's 10-bit DC is 4 × the sum, then dequantised as in version 2.

Sources: FFmpeg's `mdec.c` and jpsxdec. `engine/src/format/mdec.c` decodes both versions. Basis: all 80 frames decode; frame 25 differs from FFmpeg's decode by 0.13 / 255 on average; `tests/test_str.c` checks a hand-built version 3 macroblock against the same one in version 2.

## Verification

- `engine/tests/test_str.c`: hand-built bitstreams with the pixels worked out by hand (an empty macroblock is grey `808080`; a lone DC of +100 gives Y 153; a chroma DC of +64 gives `967580`; escape and table-coded AC give ±2 at a block's edges; the failure modes), and, with a disc tree, every frame of every movie decodes with no errors, in order, with audio the same length as the video.
- `tools/formats/str_check.py ENGINE DISC MOVIE [FRAME ...]` compares the engine's frame with ffmpeg's `mdec` decode: about 48 dB PSNR and a mean difference under 1 of 255 (black frames identical). ffmpeg's IDCT and colour conversion differ from the console's, so it is a close oracle and not an exact one.
