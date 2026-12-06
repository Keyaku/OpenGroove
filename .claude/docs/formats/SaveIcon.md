# The memory card save's header and icon

The game's save header is in the E executable `SCES_013.13`'s data at file offset `0x45844` (vaddr `0x80055044`), the only `"SC"` + icon-flag match in the file. Layout (the standard PS1 memory card file header):

| offset | size | field | value |
|---|---|---|---|
| +0x00 | 2 | magic | `"SC"` |
| +0x02 | 1 | icon flag | `0x11`: one icon frame (static); the NTSC-U build's header (`0x80054ef0`) has `0x13`, three frames, and a 0x300-byte block (`decomp/ntsc.md`) |
| +0x03 | 1 | block count | `0x01` |
| +0x04 | 64 | title, Shift-JIS | the game's name in full-width letters |
| +0x60 | 32 | palette | 16 RGB555 entries; entry 0 is `0x0000` (clear) |
| +0x80 | 128 | frame 0 | 16 x 16, 4bpp, low nibble first |

Read back from the executable: 10 of the 16 palette entries non-zero; frame 0 has 124 pixels of entry 0 (clear) and 132 drawn. Engine: `app/icons.c` `bust_icon_save_image` (the Steam small icon, `engine/DISTRIBUTION.md`); `tests/test_icons.c` checks the counts.
