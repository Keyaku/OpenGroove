/* icons.h — the port's application icons, made from the user's own disc (.claude/docs/engine/DISTRIBUTION.md): the Steam icons (the small
 * one the memory card save's icon, the others the logo on black; the page background and header capsule the title picture),
 * the Android launcher icon and the iOS home-screen icon (the logo on black). Without the disc's art they are the engine's own
 * icon (packaging/linux/io.github.Keyaku.OpenGroove.svg, drawn by icons.c). The images are game content when made from the disc: written outside the repository. */
#ifndef BUST_APP_ICONS_H
#define BUST_APP_ICONS_H

#include "../format/assets.h"

/* An RGBA image, rows top to bottom. */
typedef struct { int w, h; u8 *rgba; } bust_icon_image;

/* The save's icon: frame 0 of the memory card header in the executable (16 x 16, 4bpp, palette entry 0 clear); false
 * without it. The header is the edition's (game/region.h): PAL's has one frame, NTSC-U's three (an animation the BIOS
 * cycles through); bust_icon_save_frame gives frame k of bust_icon_save_frames. */
bool bust_icon_save_image(bust_assets *a, bust_icon_image *out);
int bust_icon_save_frames(bust_assets *a);
bool bust_icon_save_frame(bust_assets *a, int frame, bust_icon_image *out);
/* The logo on black: HIRO's stage texture's (.claude/docs/engine/DISTRIBUTION.md), 128 x 28; false without it. */
bool bust_icon_logo_image(bust_assets *a, bust_icon_image *out);
/* The title picture (TITLE.DFS entries 0 and 1), 512 x 256; false without it. */
bool bust_icon_title_image(bust_assets *a, bust_icon_image *out);

/* A size x size icon: `src` fitted into `fill` of the width (box-filtered down, or by whole pixels up when `pixel_art`),
 * centred on black (or on clear when `clear` and the source's clear pixels stay clear); with no source, the engine's
 * own icon: its rounded plate on clear when `clear`, else the plate over the whole square. */
bool bust_icon_render(bust_icon_image const *src, int size, f32 fill, bool pixel_art, bool clear, bust_icon_image *out);
/* The same at w x h: the source fitted whole (fill of the narrower fit), bilinear when enlarged (not pixel art). */
bool bust_icon_render_wh(bust_icon_image const *src, int w, int h, f32 fill, bool pixel_art, bool clear, bust_icon_image *out);

void bust_icon_free(bust_icon_image *im);

/* The window's icon, size x size: the save's icon (pixel art on clear) when `a` has it, else the engine's. */
bool bust_icon_window(bust_assets *a, int size, bust_icon_image *out);
/* Writes every icon under `out` (steam/, android/res/mipmap-*, android/res/drawable-*): from the disc's art when `a`
 * has it, else the engine's own. Returns the number of files written, -1 on a write failure. */
int bust_icons_write(bust_assets *a, char const *out);

#endif
