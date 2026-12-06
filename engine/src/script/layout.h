/* layout.h — the screens' coordinates as data (scripts/data/layout/<set>.bdat, .claude/docs/engine/LAYOUT.md).
 *
 * A value is `screen.key` (the file's [screen] section, `key = values`): integers in console units (256 tall, the 512-wide
 * composition of app/view.h), led by an optional anchor word. The art set's file is read first (layout/ja.bdat on the
 * Japanese edition), then layout/intl.bdat; in each, `key@<REGION>` (PAL, NTSC-U, JA) wins over `key`. A mod's copy of a
 * file wins (bust_engine_file). Values are parsed once and kept until the edition, the content or the language changes.
 *
 * The anchor says where a position stays when the frame is not the console's 512 x 256 (a wide window shows more width; a
 * window narrower than 4:3 shows more height, the fit of app/view.h). Its letters, in any order:
 *   x: `c` (the default) the 512 composition centred in the frame; `l` the frame's left edge; `r` its right edge.
 *   y: none (the default) the composition's 256 lines (centred); `t` the visible top; `b` the visible bottom.
 * The numbers are the 512 x 256 frame's in every case, so every anchor draws the same at 4:3: an `r` x of 500 is 12 from the
 * right edge, a `b` y of 232 is 24 above the bottom. */
#ifndef BUST_APP_LAYOUT_H
#define BUST_APP_LAYOUT_H

#include "../util/bust_a_groove.h"

enum { BUST_LAY_MAX = 160 };  /* the numbers a value holds at most */

enum { BUST_LAY_X_C = 0, BUST_LAY_X_L = 1, BUST_LAY_X_R = 2, BUST_LAY_Y_T = 4, BUST_LAY_Y_B = 8 };

/* The numbers of `name` ("screen.key"), their count into *n (may be NULL); NULL (and *n 0) when no file has it, which is
 * reported once. */
s16 const *bust_lay(char const *name, int *n);
/* As bust_lay, for a value that may well be missing (a title's word the label sheets may hold): not reported. */
s16 const *bust_lay_quiet(char const *name, int *n);
/* The numbers of `name`, BUST_LAY_MAX of them, zeros past its own (all zeros, reported once, when no file has it). */
s16 const *bust_layv(char const *name);
/* As bust_layv, `name` printf-formatted. */
BUST_PRINTF(1, 2)
s16 const *bust_layvf(char const *fmt, ...);
/* Number i of `name` (0 when it has fewer). */
int bust_lay_i(char const *name, int i);
/* The anchor letters of `name` (BUST_LAY_*; 0 without). */
int bust_lay_anchor(char const *name);
/* `name` printf-formatted (a language's or a slot's key: "menu.row_%c%d"), then as bust_lay. */
BUST_PRINTF(2, 3)
s16 const *bust_layf(int *n, char const *fmt, ...);

/* The frame the anchors resolve against: its width and the visible drawing range in y (the renderer's view: app/view.h),
 * and where the 512 x 256 composition sits for each anchor, laid out on the layout tree (app/ui_tree.h): x[0] centred
 * ((w - 512) / 2, C's halving), x[1] at the left edge, x[2] at the right; y[0] the frame's line 0, y[1] the view's top,
 * y[2] its bottom. */
typedef struct { int w, top, bottom; int x[3], y[3]; } bust_lay_frame;
struct bust_renderer;
bust_lay_frame bust_lay_frame_make(int w, int top, int bottom);
bust_lay_frame bust_lay_frame_of(struct bust_renderer *r);
/* An x / y of the 512 x 256 frame as the frame's, by `anchor`. */
int bust_lay_ax(int anchor, int x, bust_lay_frame const *f);
int bust_lay_ay(int anchor, int y, bust_lay_frame const *f);
/* Number i of `name` as an x (or a y), by the value's anchor. */
int bust_lay_x(char const *name, int i, bust_lay_frame const *f);
int bust_lay_y(char const *name, int i, bust_lay_frame const *f);

/* Forget the parsed values (tests; the cache follows the edition, the content and the language by itself). */
void bust_lay_reset(void);

#endif
