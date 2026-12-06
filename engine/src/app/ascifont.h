/* ascifont.h — the original's UI font (DFS1/ASCIFONT.DFS, the text system at EXE 0x8001e9dc): proportional glyphs of a 4bpp sheet,
 * 16 palette rows, the metrics from the EXE's font-0 glyph table (view_tables.c). */
#ifndef BUST_APP_ASCIFONT_H
#define BUST_APP_ASCIFONT_H

#include "../format/assets.h"
#include "../gfx/gfx.h"

typedef struct bust_ascifont { u32 tex; } bust_ascifont;

bool bust_ascifont_load(bust_ascifont *f, bust_assets *a, bust_renderer *r);
void bust_ascifont_free(bust_ascifont *f, bust_renderer *r);

/* Fonts 0..3 of the EXE's text system (font 2 is the menus' wide bold face). The pixel width of a string (text_measure, 0x8001f084). */
/* True when `font` has a glyph for the character `c` (a space has none). */
bool bust_ascifont_has(int c, int font);
/* Whether text can be drawn: the disc's font loaded, or (a content-less build) the open font standing in for it. */
bool bust_ascifont_ready(bust_ascifont const *f);
int bust_ascifont_width(char const *s, int font);
/* The font's glyph cell height (its line's height). */
int bust_ascifont_cell(int font);

/* Draws a string at (x, y) of the original's 512 x 256 screen (offset by ox, oy) in palette row `pal`, as text_put_string
 * lays it out: pen advance 1 + glyph width, 9 for a blank; ^ ~ ` } { sit centred above the previous glyph and | below it. */
void bust_ascifont_draw(bust_ascifont const *f, bust_renderer *r, int ox, int oy, int x, int y, char const *s, int font, int pal);
/* As bust_ascifont_draw, the text squeezed (or stretched) horizontally by sx from x. */
/* The glyphs' OT depth: 0 (over everything, the default); a screen that layers text among its sprites sets theirs while it
 * draws (the main menu's text rows under the header band). */
extern u16 bust_ascifont_depth;
/* The glyphs' shade, 0x80 the sheet's own colours (the default); a screen fading out sets its fade while it draws. */
extern u8 bust_ascifont_shade;
void bust_ascifont_draw_sx(bust_ascifont const *f, bust_renderer *r, int ox, int oy, int x, int y, char const *s, int font, int pal, f32 sx);

#endif
