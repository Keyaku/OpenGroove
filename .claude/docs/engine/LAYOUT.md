# The screens' coordinates as data

The positions and sizes the screens draw at are data: `engine/scripts/data/layout/intl.bdat` (PAL and NTSC-U) and `layout/ja.bdat` (the Japanese art set's differences; a key it lacks is `intl.bdat`'s). A mod's copy of either file wins (`bust_engine_file`). The C keeps the drawing (what is drawn, in which order, from which texture) and names each value; the files give the numbers. Which pictures are drawn is the art set's `assets/art/<set>.bdat` (`PORTABILITY.md` "The front end's art layout").

## The file

One section per screen (`[menu]`, `[select]`, `[versus]`, `[hud]`, `[list]`, `[look_original]`, ...), `key = [anchor] numbers`. A value is read as `screen.key` (`script/layout.h` `bust_lay`, `bust_layv`, `bust_lay_i`), parsed once and kept until the edition, the content or the language changes (`script/layout.c`: a hashed cache keyed by the name). A section may be split in several blocks; the first block holding the key is read. `key@PAL`, `key@NTSC-U` or `key@JA` is that edition's value and wins over `key` (the title's PUSH START, 171 on both 60 Hz editions). A key no file has is reported once on stderr and reads as zeros; `bust_lay_quiet` is for keys that may be missing (a title's word the label sheets may hold).

Numbers are console units: 256 tall, the 512-wide composition of `app/view.h`. Sheet windows are `x y u v w h` (a screen position, then the texels), several windows on one key following each other. The NTSC-U disc's own values, where its layout differs, are kept as comments: the engine draws PAL's layout on both editions (`REGIONS.md` "One layout for both editions"). Every value's source (the original's function, packet or table) is in the comment above it.

## Anchors

A value may start with an anchor word, letters in any order:

| letter | x / y | the number is from |
|---|---|---|
| `c` (default) | x | the 512 composition, centred in the frame |
| `l` | x | the frame's left edge |
| `r` | x | the frame's right edge (`x + w - 512`) |
| (none) | y | the composition's 256 lines |
| `t` | y | the visible top |
| `b` | y | the visible bottom (`y + bottom - 256`) |

The numbers are the 512 x 256 frame's in every case, so all anchors draw the same at 4:3 and differ only on other shapes: `r 508` is 4 units from the right edge, `b 246` 10 above the bottom. `bust_lay_x` / `bust_lay_y` resolve a value against `bust_lay_frame_of(r)`, whose compositions are laid out on the layout tree (`bust_lay_frame_make`; MENUS.md "The layout tree"): the frame from line 0 with the 512 x 256 composition centred in its row (`(w - 512) / 2`, C's halving, also for a frame narrower than 512) and floating at its left and right edges, and the view floating in it with the composition at its top and bottom. A value adds its numbers to its anchor's composition. `tests/test_layout.c` checks every width 256 to 1400 against the plain arithmetic in the table. The disc's art keeps `c`; the port's own pieces use the edges (the HUD's score display: `l` / `r` / `b`). The bottom bar, the help box, the lists and the notices sit on the visible bottom; the touch buttons are laid out on the frame's corners.

## Fit: frames narrower than 4:3

A wider frame shows more width at the same 256 lines (Hor+; `app/view.h`). A frame narrower than 4:3 (5:4, a portrait screen) keeps the 512 units and shows more height instead (Vert+): `bust_view_for` gives `view_w` 512, `view_h` = 512 x 2/3 / aspect and `y_shift` = (view_h - 256) / 2; the app sets the renderer's view y origin to `-y_shift`, so the console's 256 lines are centred and everything drawn in them is unchanged. 1280 x 1024 is 512 x 273 (8 above and below), 1080 x 1920 is 512 x 607 (175).

- The visible range is `bust_gfx_view_top(r)` .. `bust_gfx_view_bottom(r)` (0 .. 256 on a frame at least 4:3 wide); `bust_gfx_origin_y` is 0 under the fit (the view's origin already centres the band). Full-frame fills (the list screens, the template backdrop, the settings and saves without the menus' font, the wait box) cover the visible range; the bar, the help box, the lists' bottom, the notices and the HUD's gauge are on the visible bottom.
- The 3D: the perspective projection is centred on the 256 lines with its 256-line focal length, so a taller view shows more above and below; the original and enhanced projections are in console space and centred by the view's origin.
- Input: the mouse's y is the drawing space's (`main.c`: + the view's top); the touch overlay lays out in the frame's own coordinates and draws at + the view's top.

## Checks

Builds are compared in capture runs (`--shot F --shot-frame N`: one game frame a loop, so a run draws the same frames every time):

- `scripts/auto/layout_tour.lua` (a shot every 10 frames) covers the front end without a round: the title, the main menu, the 1P select browsed and its mode switched, the versus select's cursors moved, the practice and Dance View selects, every option list and page with its rows walked. Two runs of one build give 447 byte-identical shots (the lists' noise clock takes the wall clock's time in a capture, `main.c` `ui_ticks`). Two builds give the same 447 shots on PAL, NTSC-U and the Japanese disc at 16:9, on PAL at 4:3, and on a PAL tree without `DFS1/` (the template screens).
- `--battle --stage S` at frames 300 / 700 / 1500 / 2500, FRIE's and KAPO's stages, on three discs: the 24 HUD frames are byte-identical between builds. `--dview 2` with its menu and with the free camera at frames 200 / 500, three discs: identical. The loading page (a Story round started by an automation): every frame both runs drew is identical (their count varies with the load).
- The content extracted from the PAL disc (the menus' cut font included) is identical file for file.
- The fit at 1280 x 1024: the layout tour runs through (447 shots, 512 x 273); the title is letterboxed 8 lines above and below, the header band reaches into the top margin (it starts at y -8), the bar is on the visible bottom.
- `tests/test_layout.c` (the values, an edition's variant, the Japanese file, the anchors, the fit's frame), `tests/test_view.c` (the fit's sizes and visible range), `tests/test_mods.c` (the art set's lookups).

## Adding a value

Name it in the screen's section (a new section is a new screen), give the numbers and their source in a comment, read it where it is drawn (`bust_layv("screen.key")[i]`); a Japanese difference goes in `ja.bdat` under the same key. Keys are read by name each frame from the cache, so a value may be read where it is used.
