/* ff_screen.c — a chip's screen of buffers changed at its blanks (ff_screen.h). */
#include "ff_screen.h"

#include <string.h>

#include "../util/sect.h"

void bust_ff_screen_init(bust_ff_screen *const s, bust_ff_screen_calls const *const calls, u32 const on)
{
	memset(s, 0, sizeof *s);
	s->c = *calls;
	bust_ff_screen_reset(s, on);
}

void bust_ff_screen_reset(bust_ff_screen *const s, u32 const on)
{
	s->on = on;
	s->pending = s->ready = BUST_FF_NO_BUFFER;
}

u32 bust_ff_screen_advance(bust_ff_screen *const s)
{
	u32 const now = s->c.count(s->c.self);
	s->seen = now;
	if (s->pending != BUST_FF_NO_BUFFER && (s32)(now - s->pending_blank) >= 0) {
		s->on = s->pending;
		s->up_blank = s->pending_blank;
		s->pending = BUST_FF_NO_BUFFER;
		if (s->up_count == BUST_FF_SCREEN_UPS) {   /* nobody asks: the newest are kept */
			memmove(s->ups, s->ups + 1, (BUST_FF_SCREEN_UPS - 1) * sizeof *s->ups);
			s->up_count--;
		}
		s->ups[s->up_count++] = s->up_blank;
	}
	if (s->ready == BUST_FF_NO_BUFFER || s->pending != BUST_FF_NO_BUFFER || (s32)(now + 1 - s->ready_due) < 0) {
		return now;
	}
	s->c.set(s->c.self, s->ready);
	s->pending = s->ready;
	s->ready = BUST_FF_NO_BUFFER;
	s->pending_blank = s->c.count(s->c.self) + 1;   /* a blank that began during the call is counted as too soon for it */
	return now;
}

void bust_ff_screen_next_blank(bust_ff_screen const *const s)
{
	int const line = s->c.line ? s->c.line(s->c.self) : 0;
	if (s->c.count(s->c.self) != s->seen) {
		return;
	}
	if (s->c.line && line >= s->c.lines - s->c.near_lines) {
		u32 const t0 = s->c.micros(s->c.self);
		bool late = false;
		while (!late) {   /* the count is read after the clock: this thread may have stood between the two */
			late = s->c.micros(s->c.self) - t0 >= s->c.near_us;
			if (s->c.count(s->c.self) != s->seen) {
				return;
			}
		}
	}
	s->c.wait(s->c.self);
}

void bust_ff_screen_wait(bust_ff_screen *const s)
{
	BUST_SECT("vblank", bust_ff_screen_next_blank(s));
	(void)bust_ff_screen_advance(s);
}

void bust_ff_screen_drain(bust_ff_screen *const s)
{
	(void)bust_ff_screen_advance(s);
	while (s->pending != BUST_FF_NO_BUFFER || s->ready != BUST_FF_NO_BUFFER) {
		bust_ff_screen_wait(s);
	}
}

void bust_ff_screen_enqueue(bust_ff_screen *const s, u32 const at, int const blanks)
{
	(void)bust_ff_screen_advance(s);
	while (s->ready != BUST_FF_NO_BUFFER) {
		bust_ff_screen_wait(s);
	}
	s->ready = at;
	s->ready_due = (s->pending != BUST_FF_NO_BUFFER ? s->pending_blank : s->up_blank) + (u32)blanks;
	s->unpaced = false;
	(void)bust_ff_screen_advance(s);
}

void bust_ff_screen_put(bust_ff_screen *const s, u32 const at)
{
	(void)bust_ff_screen_advance(s);
	s->ready = at;
	s->ready_due = s->c.count(s->c.self) + 1;
	s->pending = BUST_FF_NO_BUFFER;
	s->unpaced = true;
	(void)bust_ff_screen_advance(s);
}

u32 bust_ff_screen_draw(bust_ff_screen *const s, u32 const *const frames, int const count, u32 const keep)
{
	for (;;) {
		(void)bust_ff_screen_advance(s);
		bool shown = false;   /* the one on the screen is one of them */
		for (int i = 0; i < count; i++) {
			u32 const at = frames[i];
			if (!bust_ff_screen_holds(s, at) && at != keep) {
				return at;
			}
			shown = shown || at == s->on;
		}
		if (s->unpaced && shown && s->on != keep && s->on != s->pending) {
			return s->on;
		}
		bust_ff_screen_wait(s);
	}
}

int bust_ff_screen_shows(bust_ff_screen *const s, u32 *const blank, int const max)
{
	(void)bust_ff_screen_advance(s);
	int const n = s->up_count < max ? s->up_count : max;
	memcpy(blank, s->ups, (size_t)n * sizeof *blank);
	s->up_count -= n;
	memmove(s->ups, s->ups + n, (size_t)s->up_count * sizeof *s->ups);
	return n;
}
