/* pace.h — the draws' deadline and the game clock's frames (platform/sdl.c bust_platform_wait_frame), apart from SDL so a
 * test can drive them. */
#ifndef BUST_UTIL_PACE_H
#define BUST_UTIL_PACE_H

#include "bust_a_groove.h"

/* The next draw's deadline after `next` (the last one, 0 none) at `now`, `period` apart (microseconds). The deadlines step
 * by whole periods from the last one, so a frame's work is inside its period; a deadline already more than two periods
 * past is now (the draw goes at once, and the steps restart from it: no burst of catch-up draws); the wait is never longer
 * than a period. Up to two periods late the steps hold: a loop that draws every other pass (the PS1 types at twice the
 * console's rate) and whose drawn pass takes more than a period, then waits for the screen, runs its next two passes
 * without a wait and keeps a picture every two periods; restarted there, the pass after the drawn one would wait a
 * whole period more, a picture every three. */
static inline u64 bust_pace_next(u64 next, u64 now, u64 period)
{
	if (next > now + period) {
		next = 0;   /* a clock that went back (or a deadline from another clock): never wait past a period */
	}
	u64 n = next ? next + period : now + period;
	return n + 2 * period < now ? now : n;
}

/* The game frames that passed by `now` since the game clock's last whole one, `*last` (microseconds; 0 starts the clock
 * at `now`), `period` apart: the whole periods are taken off the clock (fractional: they add up without rounding), a
 * clock ahead of `now` gives none, and a second's worth is the most a call returns. `*frac` is the part of a frame past
 * the last whole one (0..1).
 * `now` is the caller's moment for the pass. A loop whose passes follow one another at even times reads the clock; one
 * that runs a picture's passes back to back after a blank of the screen (a pass of ticks, then the drawn one) gives
 * that blank's time to both: read at each pass's own time, the drawn pass's count would follow the first's work, and
 * a first pass that ran long (two ticks) would hand the drawn one a third, the picture's cost rising with itself. */
static inline int bust_pace_game_frames(f64 *const last, u64 const now, f64 const period, f32 *const frac)
{
	if (*last <= 0.0) {
		*last = (f64)now;
	}
	int frames = 0;
	if ((f64)now > *last) {
		frames = (int)(((f64)now - *last) / period);
		*last += (f64)frames * period;
		if (*last > (f64)now) {
			*last = (f64)now;
		}
	}
	if (frames > (int)(1e6 / period)) {
		frames = (int)(1e6 / period);
	}
	f32 const f = (f64)now > *last ? (f32)(((f64)now - *last) / period) : 0.0f;
	*frac = f > 1.0f ? 1.0f : f;
	return frames;
}

/* A fixed-rate screen's blanks as the loop's clock (app/chip.c bust_chip_pace). A picture's passes share a slot of blanks: the
 * passes that picture took, `q` blanks each. The first pass of a slot (`pass` 1) begins `slot` blanks, the slot before's
 * length, after the anchor (the blank the slot before began at); the second follows at once; each one after (a pass that
 * showed nothing) waits a pass's blanks. The blank the pass may begin at: now, when it has passed. The caller makes
 * the blank a slot's first pass begins at the new anchor, so a slot that ran over is not made up for: the next begins
 * at once and the ones after it keep that blank's phase. */
static inline u32 bust_pace_slot_begin(u32 const anchor, u32 const slot, u32 const pass, u32 const q)
{
	return pass <= 1 ? anchor + slot : anchor + (pass - 2) * q;
}

/* The time of the screen's last blank when the loop did not wait for it: `blanks` of `period` after `at`, the time of
 * the last one it did wait for (0: none), never ahead of `now` nor a period behind it (microseconds). A pass that
 * begins late takes the game's clock as of its blank, as one that waited for it does: the pictures then show the
 * game a blank apart, however their passes' starts fell. */
static inline u64 bust_pace_blank_time(u64 const at, u32 const blanks, u64 const period, u64 const now)
{
	u64 const t = at + (u64)blanks * period;
	if (!at || t > now || !period) {
		return now;
	}
	return now - t < period ? t : now - (now - t) % period;
}

#endif
