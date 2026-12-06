/* debugctl.c — the debug controls. */
#include "debugctl.h"

void bust_debug_init(bust_debug_ctl *const d)
{
	if (!d) {
		return;
	}
	d->paused = false;
	d->reset_cool = 0;
	d->was_p = false;
	d->was_r = false;
}

static bool key_down(u8 const *const keys, int const key_count, int const key)
{
	if (!keys || key < 0 || key >= key_count) {
		return false;
	}
	return (keys[key / 8] & (1u << (key % 8))) != 0;
}

bust_debug_action bust_debug_poll(bust_debug_ctl *const d, u8 const *const keys, int const key_count,
	bool *const paused)
{
	if (!d) {
		return BUST_DEBUG_NONE;
	}
	bool const p = key_down(keys, key_count, BUST_DEBUG_KEY_PAUSE);
	bool const r = key_down(keys, key_count, BUST_DEBUG_KEY_RESET);

	bust_debug_action action = BUST_DEBUG_NONE;

	/* The pause toggles on the press, not on the hold, from the caller's state (the console pauses and resumes too: a
	 * state of its own went stale, and the next press did nothing) */
	if (p && !d->was_p) {
		d->paused = paused ? !*paused : !d->paused;
		if (paused) {
			*paused = d->paused;
		}
		action = BUST_DEBUG_PAUSE;
	}
	d->was_p = p;

	/* The reset fires on the press, and only when the cooldown has run
	 * out. */
	if (d->reset_cool > 0) {
		d->reset_cool--;
	}
	if (r && !d->was_r && d->reset_cool == 0) {
		d->reset_cool = BUST_DEBUG_RESET_COOLDOWN;
		action = BUST_DEBUG_RESET;
	}
	d->was_r = r;

	return action;
}
