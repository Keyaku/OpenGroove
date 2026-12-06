#include "ambience.h"

void bust_ambience_init(bust_ambience *const a)
{
	a->floor = a->target = a->cur = a->from = BUST_AMBIENCE_BASE;
	a->mode = -1;
	a->len = a->tick = 0;
}

void bust_ambience_swell(bust_ambience *const a, u16 const frames, u8 const target, u8 const floor)
{
	a->mode = 0; a->target = target; a->floor = floor;
	a->tick = 0; a->len = (s16)frames; a->from = a->cur;
}

void bust_ambience_rise(bust_ambience *const a, u16 const frames, u8 const target)
{
	a->mode = 1; a->target = target; a->floor = 0;
	a->tick = 0; a->len = (s16)frames; a->from = a->cur;
}

void bust_ambience_fall(bust_ambience *const a, u16 const frames, u8 const target)
{
	a->mode = 2; a->target = target; a->floor = 0;
	a->tick = 0; a->len = (s16)frames; a->from = a->cur;
}

int bust_ambience_update(bust_ambience *const a)
{
	if (a->mode == -1) {
		return -1;
	}
	a->tick++;
	s32 t = a->tick, len = a->len, level;
	if (len < t || len == 0) {
		a->mode = -1; return -1;
	}
	if (a->mode == 1) {
		if (a->target <= a->cur) {
			a->mode = -1; return -1;
		}
		s32 const frac = (t << 12) / len, span = (s32)a->target - (s32)a->from;
		level = frac * span / 0x1000 + a->from;
	} else if (a->mode == 0) {
		s32 const half = (len - (len >> 31)) >> 1;
		if (half > 0 && half <= t) {
			/* the falling half: from the target back to the floor */
			level = (0x1000 - ((t - half) * 0x1000) / half) * ((s32)a->target - (s32)a->floor);
			level = level / 0x1000 + a->floor;
			a->cur = (u8)level;
			return a->cur;
		}
		if (a->target <= a->cur) {
			return -1;
		}
		s32 const frac = (t << 12) / len, span = (s32)a->target - (s32)a->from;
		level = frac * span / 0x1000 + a->from;
	} else {
		if (a->cur <= a->target) {
			a->mode = -1; return -1;
		}
		s32 const span = (s32)a->from - (s32)a->floor;
		s32 const frac = 0x1000 - (t << 12) / len;
		level = frac * span / 0x1000 + a->floor;
	}
	a->cur = (u8)level;
	return a->cur;
}
