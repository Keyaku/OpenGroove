/* ui_font.h — the port's small text (the menus' help box, the bar's keycaps, the leave tags): the HUD's 5 x 7 glyphs set
 * proportionally (each glyph as wide as its lit columns, one column apart; a space 3), from one texture atlas uploaded once,
 * coloured through the polygon's shade. Drawn in the frame's polygon pass. */
#ifndef BUST_APP_UI_FONT_H
#define BUST_APP_UI_FONT_H

#include "../gfx/gfx.h"

enum {
	BUST_UI_FONT_H = 7,       /* a line's glyph height */
	BUST_UI_FONT_LINE = 9,    /* a line's pitch */
};

/* The atlas, made for `r` once (again after bust_ui_font_free); 0 when it cannot be made. */
u32 bust_ui_font_texture(bust_renderer *r);
void bust_ui_font_free(bust_renderer *r);

/* The pixel width of `s` (no trailing gap). */
int bust_ui_text_width(char const *s);
/* Draws `s` at (x, y) in `rgb`; returns its width. */
int bust_ui_text(bust_renderer *r, int x, int y, char const *s, u32 rgb);
/* `s` cut to fit `max_w` with "..." at the end (out holds `size` bytes); true when it had to be cut. */
bool bust_ui_text_fit(char const *s, int max_w, char *out, int size);

/* `s` word-wrapped into at most `max_lines` lines of `max_w` pixels (each line at most 95 characters); the last line ends in
 * "..." when the text does not fit (`*overflow` then true). Returns the lines used. */
enum { BUST_UI_LINE_MAX = 96 };
int bust_ui_text_wrap(char const *s, int max_w, char lines[][BUST_UI_LINE_MAX], int max_lines, bool *overflow);

/* BUST_TEXT_LOG=1: each text cut to fit (`full` shown as `shown` in `room` pixels) or drawn past the frame's edge
 * (x0..x1 outside 0..frame_w) is logged once, for checking the translations against their boxes. */
void bust_text_log_cut(char const *full, char const *shown, int room);
/* The texts cut since the last reset, the last one's whole text in `last` (tests: nothing may be cut). */
int bust_text_cuts(char *last, size_t size);
void bust_text_cuts_reset(void);
void bust_text_log_edge(char const *s, int x0, int x1, int frame_w);

#endif
