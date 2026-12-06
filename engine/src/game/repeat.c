#include "repeat.h"

#include "matcher.h"

bool bust_repeat_step(bust_repeat *const r, bool const pressed, bool const held)
{
	if (pressed) {
		r->timer = 0;
		r->fast = false;
		return true;
	}
	if (!held) {
		r->timer = 0;
		r->fast = false;
		return false;
	}
	if (r->timer < 255) {
		r->timer++;
	}
	if (r->timer >= (r->fast ? BUST_REPEAT_NEXT : BUST_REPEAT_FIRST)) {
		r->timer = 0;
		r->fast = true;
		return true;
	}
	return false;
}

u32 bust_dir_repeat_step(bust_dir_repeat *const r, u32 const pressed, u32 const held)
{
	static u32 const bits[4] = { BUST_PAD_UP, BUST_PAD_DOWN, BUST_PAD_LEFT, BUST_PAD_RIGHT };
	u32 fired = 0;
	for (int i = 0; i < 4; i++) {
		if (bust_repeat_step(&r->dir[i], (pressed & bits[i]) != 0, (held & bits[i]) != 0)) {
			fired |= bits[i];
		}
	}
	return fired;
}
