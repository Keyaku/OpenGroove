# Disc images: .cue / .bin / .iso

How the tools read the game's files straight from a disc dump. Readers: `engine/src/format/discimg.c` (C, used by `bustpack` and the Android import; it also takes `fd:N`, an open descriptor read through a copy, for a document handed over without a path) and `tools/formats/disc_image.py` (Python, used by `tools/extract_stage.py` / `extract_character.py --disc`). Both write the same disc tree, byte for byte, as the hand-extracted `proprietary/disc/pal` for the English trees (checked by `engine/tests/test_discimg.c` over the .cue, the .bin and the .iso, and by `diff -r` of the two readers' outputs). The C reader keeps every language (E/F/G/I/S); `disc_image.py` writes English only unless given `--lang LETTERS|all`. The NTSC-U disc also carries all five languages' trees (its menu offers E and S).

## Inputs

| Input | Sector | User data offset | How it is recognised |
|---|---|---|---|
| `.cue` + `.bin` | from the first `TRACK` line: `MODE2/2352` → 2352, offset 24; `MODE1/2352` → 2352, offset 16; `MODE1/2048` / `MODE2/2048` → 2048, offset 0 | | the first `FILE` line names the `.bin`, relative to the sheet's directory |
| bare `.bin` | 2352 | 24 (16 when byte 15, the mode, is 1) | size a multiple of 2352 and the 12-byte sync `00 FF×10 00` at offset 0 |
| `.iso` (cooked) | 2048 | 0 | size a multiple of 2048 |

The EU dump: `Bust a Groove.cue` is one `MODE2/2352` track; the `.bin` is 517,957,440 bytes = 220,220 raw sectors; the `.iso` conversion is 451,010,560 bytes = the same 220,220 sectors cooked to 2048 bytes.

## Raw sector layout (Mode 2, 2352 bytes)

| Offset | Size | Field |
|---|---|---|
| 0 | 12 | sync `00 FF FF FF FF FF FF FF FF FF FF 00` |
| 12 | 4 | header: minute, second, frame (BCD), mode (2) |
| 16 | 8 | subheader, twice: file, channel, **submode**, coding |
| 24 | 2048 / 2324 | user data: Form 1 / Form 2 (submode bit `0x20`) |
| 2072 / 2348 | 280 / 4 | Form 1: EDC + ECC; Form 2: EDC |

## ISO 9660

- The primary volume descriptor is sector 16: type byte 1, `CD001` at bytes 1..5; the root directory record is 34 bytes at offset 156 (extent LBA at +2, data size at +10, both stored both-endian; the little-endian half is read).
- A directory's records do not cross a sector boundary; a zero length byte ends a sector's records. Per record: length (+0), extent LBA (+2), size (+10), flags (+25, bit 1 = directory), name length (+32), name (+33). Names `\0` and `\1` are `.` and `..`; the `;1` version suffix and a trailing `.` (a file with no extension) are dropped.

## Form 2 files

A file any of whose sectors has the submode's Form 2 bit is written as its **raw 2352-byte sectors** (`size / 2048` sectors × 2352): the layout the engine's XA reader (`format/music.c`) and STR reader (`format/str.c`) take, and what the hand-extracted tree holds. On this disc these are the 5 `XA/DANCEXA*.XA` files and the 12 `STR/*.STR` movies (17 files; every other file is Form 1).

A cooked `.iso` keeps only the first 2048 bytes of each sector, so a Form 2 sector has lost 276 of its 2324 bytes: the XA music and the movies cannot be rebuilt from it. The readers skip `XA/` and `STR/` from a cooked image with a message; everything else extracts identically (160 files in `disc_image.py`'s English scope, 432 with `discimg.c`'s five locales).

## Scope

`disc_image.py` writes only the English locale's trees by default: `PLAYER1F/G/I/S`, `PLAYER3F/G/I/S`, `STAGEF/G/I/S` and the 26 MB `DUMMY.BIN` padding file are left out (13 entries), giving 177 files, 412,807,857 bytes; `--lang` adds locales. The C reader (`discimg.c`) extracts all five locales' trees and still leaves `DUMMY.BIN` out.
