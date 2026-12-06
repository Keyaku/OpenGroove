/* sel_slide.c — see sel_slide.h. */
#include "sel_slide.h"

#include "../util/math.h"

void bust_sel_slide_init(bust_sel_slide *const s, int const slot)
{
	s->shown = slot;
	s->phase = BUST_SLIDE_IDLE;
	s->dir = 0;
	s->angle = 0;
	s->step = BUST_SEL_SLIDE_STEP;
}

void bust_sel_slide_step(bust_sel_slide *const s, int const cursor, int const dir)
{
	/* a phase that reached 0x400 was drawn at its end last tick: the next one starts (0x800a3fbc / 0x800a3cac's ends) */
	if (s->phase == BUST_SLIDE_OUT && s->angle >= 0x400) {   /* 0x800a3bd8: the cursor's dancer, the move's direction */
		s->phase = BUST_SLIDE_IN;
		s->angle = 0;
		s->shown = cursor;
		s->dir = (u8)(dir != 0);
	} else if (s->phase == BUST_SLIDE_IN && s->angle >= 0x400) {
		s->phase = BUST_SLIDE_IDLE;
	}
	if (s->phase == BUST_SLIDE_IDLE) {   /* 0x800a3c30 */
		if (cursor == s->shown) {
			return;
		}
		s->phase = BUST_SLIDE_OUT;
		s->angle = 0;
		s->dir = (u8)(dir != 0);
	}
	int const step = s->step ? s->step : BUST_SEL_SLIDE_STEP;
	s->angle = (u16)(s->angle + step > 0x400 ? 0x400 : s->angle + step);
}

void bust_sel_slide_place(bust_sel_slide const *const s, int const rest, int const half, int const edge, int *const x, int *const width)
{
	int w = half * 2, px = rest;
	s32 const u = s->angle;
	if (s->phase == BUST_SLIDE_OUT) {
		s32 const c = bust_sin(u + 0x400);   /* 0x800a3fbc: from rest outward as the cosine falls */
		px = s->dir == 0 ? (edge * 4096 - c * (edge - rest)) >> 12 : (-half * 4096 + c * (rest + half)) >> 12;
	} else if (s->phase == BUST_SLIDE_IN) {
		s32 const sn = bust_sin(u);   /* 0x800a3cac: from outside to rest as the sine rises */
		px = s->dir == 0 ? (-half * 4096 + sn * (rest + half)) >> 12 : (edge * 4096 - sn * (edge - rest)) >> 12;
	}
	*x = px;
	*width = px + w > edge ? edge - px : w;
	if (*width < 0) {
		*width = 0;
	}
}
