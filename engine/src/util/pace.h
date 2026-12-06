/* pace.h — the draws' deadline (platform/sdl.c bust_platform_wait_frame), apart from SDL so a test can drive it. */
#ifndef BUST_UTIL_PACE_H
#define BUST_UTIL_PACE_H

#include "bust_a_groove.h"

/* The next draw's deadline after `next` (the last one, 0 none) at `now`, `period` apart (microseconds). The deadlines step
 * by whole periods from the last one, so a frame's work is inside its period; a deadline already more than a period past
 * is now (the draw goes at once, and the steps restart from it: no burst of catch-up draws); the wait is never longer
 * than a period. */
static inline u64 bust_pace_next(u64 next, u64 now, u64 period)
{
	if (next > now + period) {
		next = 0;   /* a clock that went back (or a deadline from another clock): never wait past a period */
	}
	u64 n = next ? next + period : now + period;
	return n + period < now ? now : n;
}

#endif
