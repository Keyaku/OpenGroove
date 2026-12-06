#include "music_fade.h"

void bust_music_fade_start(bust_music_fade *const f, u8 const frames)
{
	if (!f) {
		return;
	}
	f->total = frames;
	f->left = frames;
	f->fading = true;
}

void bust_music_fade_reset(bust_music_fade *const f)
{
	if (f) {
		f->total = f->left = 0, f->fading = false;
	}
}

bust_music_fade_step bust_music_fade_tick(bust_music_fade *const f, int const base, int *const volume)
{
	if (!f || !f->fading) {
		return BUST_FADE_IDLE;
	}
	u8 const left = f->left;
	f->left = (u8)(left - 1);
	if (left == 0) {
		bust_music_fade_reset(f);
		return BUST_FADE_HALT;
	}
	/* total is nonzero here: left was nonzero and never exceeds total */
	u32 const scaled = ((u32)f->left * 0x1000u * (u32)base) / f->total;
	if (volume) {
		*volume = (int)((scaled >> 12) & 0xff);
	}
	return BUST_FADE_RAMP;
}
