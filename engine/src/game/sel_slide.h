/* sel_slide.h — the 1P select's portrait slide on a cursor change (SELECT.DBI 0x800a36a0 with its two machines,
 * .claude/docs/decomp/overlay_select.md "The portrait's slide").
 *
 * The shown dancer (0x801ca86c) differs from the cursor: the portrait slides out (0x800a3fbc), then the cursor's dancer of
 * that moment is latched and slides in (0x800a3cac). Each half advances its angle 0x60 a tick to 0x400 on a sine. A down
 * move (dir 0) leaves to the right, cut at the panel's edge x 185, and enters from x = -w; an up move (dir 1) the other way.
 * Cursor moves during a slide only change what is latched next: a fast scroll shows the slot it ends on. */
#ifndef BUST_GAME_SEL_SLIDE_H
#define BUST_GAME_SEL_SLIDE_H
#include "../util/bust_a_groove.h"

enum { BUST_SLIDE_IDLE = 0, BUST_SLIDE_OUT, BUST_SLIDE_IN };

typedef struct {
	int shown;    /* the dancer slot drawn, -1 before the first latch */
	u8 phase;     /* BUST_SLIDE_* */
	u8 dir;       /* 0 down (out to the right), 1 up (out to the left): the last move's (0x801ca862) */
	u16 angle;    /* 0x801ca848: 0..0x400 within the phase */
	u16 step;     /* the angle a tick: the original's 0x60 (11 ticks a half), or the port's quick 0xab (6) */
} bust_sel_slide;

/* The original's slide (2 x 11 ticks, 0.44 s at 50 Hz) and the port's quick one (2 x 6 ticks, 0.24 s: the select's move sound,
 * cue 0x101, is 0.249 s). */
enum {
	BUST_SEL_SLIDE_STEP = 0x60,
	BUST_SEL_SLIDE_STEP_QUICK = 0xab,
};

void bust_sel_slide_init(bust_sel_slide *s, int slot);
/* One tick: `cursor` the select's slot, `dir` the last move's direction. */
void bust_sel_slide_step(bust_sel_slide *s, int cursor, int dir);
/* The portrait's left x in the panel (`rest` its idle left x, `half` its half width, `edge` the panel's right edge 185)
 * and how many of its columns show from the left: x + width is cut at `edge`. */
void bust_sel_slide_place(bust_sel_slide const *s, int rest, int half, int edge, int *x, int *width);
#endif
