# ENDING.DBI (index 4): the credits (modes 25/26)

Image `0x8009cca8..0x8009ef1e` (copy 0x2276), BSS to `0x80193170`. Only 3 functions are code: `0x8009da24..0x8009e1dc`; the 0xd7c bytes before it are data (credit strings), and the tables after it are data too (TIM tables `0x8009e1dc` and `0x8009e3bc`, glyph table `0x8009e59c`, credit records `0x8009e71c`, offsets `0x8009ef14`). Symbols `../../decomp/symbols/overlay_stage.tsv` (`ENDING@` rows).

## Mode 25 `0x8009ddb4` (init)

`text_clear_all`, `music_reset`, `clock_mode = 0`, `display_set_size(0x200, 0x100)`, `gfx_state_init`; load `dfs1\ending.bpe` (BPE, 235 015 bytes on disc) to `0x8009ef20` until `is_bpe`, `bpe_decode` after it (4-byte aligned), `tex_table_load_hl(0x8009e1dc` table `heat.tim ...`, base, 0)` then `tex_table_attach(0x8009e3bc` second TIM-name table, base, handle)`; clears the four state words `0x80193160..6c`; `xa_cue_channel`-style call `fn_8003c8d4(0xf, 0)` (inferred: starts music 0xf); `mode_index = 0x1a`.

## Mode 26 `0x8009deb0` (update)

- Page clock: `ending_page_time` (`0x80193164`) += `frame_dt`; at > 0x225 (0x226 ticks per page) and page < 12 the page advances (`0x80193160`) and the page time drops by 0x226; at 12 neither happens, and page 12 draws no picture (`0x8009dfb4`); when the page advances from 2..10, record `page - 2` of the attached TIM table `0x8009e3bc` is uploaded with `LoadImage` (`0x8004d0d8`, calls at `0x8009df4c` / `0x8009df5c`): its pixels and its CLUT; that record is the picture of the new page.
- Cross-fade: the picture (TIM-slot records, stride 0x30; page p < 3 draws record p of the table at `0x8009e1dc`, pages 3..11 draw record `p - 3` of the table at `0x8009e3bc`, computed as `0x8009e32c + 0x30 p`, `0x8009dfe4..0x8009dfec`; each table holds 9 named records and an empty one) fades with brightness `128 * t / 50` for t < 50 ticks, 128 in the middle, `128 * (0x226 - t) / 50` after t >= 500.
- Credit text: `ending_text_draw(&0x8009e71c, 0xa2, 0x100 - ending_total_time)` — the credit table scrolls up one pixel per tick (`ending_total_time` `0x80193168`); at `> 0x186c` ticks flag `0x8019316c` is set (end of scroll).
- Exit: `xa_channel == -1` (the song ended) or the active player's rising-edge word `& 0x800` (Start): `SetDispMask(0)`; mode 31 {next mode 5, overlay 5 (ADVER)} (`scene_arg_b = 5`, `scene_arg_a = 5`).

`0x8009da24 ending_text_draw(table, x, y)`: record = 12 bytes `{u16 x; u16 y; u16 palette row (added `<< 6` to the CLUT word, 0 in every PAL record); u16 0; char *str}`, ended by a null `str`; for each glyph: ASCII `0x20..0x7f` through the overlay's own glyph table `0x8009e59c` (4 bytes `{u, v, w, h}`; `w == 0` skips the glyph, the pen still advances 10), the 45 extra codes `0xb1..0xdd` through `0x8009e2aa` (0x30-byte records with offsets from `0x8009ef14`); pen advance 10 (+1 after `M`/`W`); records outside `y + 0x80 < 0x200` are culled. The codes `0xb1..0xb5` draw pictures (`ntsc.md` "The credits' pictures").
