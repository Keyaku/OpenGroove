/*
 * c_80022958_fx.c - the reaction queue and the "ambience" volume fader
 * (0x8002613c-0x800268a8).
 *
 * Reaction queue: one pending reaction id (0xffff = none) is released to the
 * reaction-object table on the third beat of a bar (.claude/docs/mechanics/Enthusiasm.md
 * "Reaction cues").
 *
 * Ambience fader: two sound objects (class 0x15 id 0xc and class 0x16 id 0xd,
 * started with volumes (7,0) and (0,7)) are driven as a hard-left / hard-right
 * pair; the fader eases a single level (ambience_cur) between a start and a
 * target over `len` frames and writes it to both objects each frame.
 * Probably the pair is the crowd ambience (the level rises when a player
 * overtakes or a combo lands).
 */
#include "c_80022958.h"

extern void fn_80035060(s32 a, s32 b, s32 c, s32 d, s32 e);	/* trigger a reaction / sound object */
extern void fn_800353b0(s32 klass, s32 left, s32 right);	/* set the two channel volumes of an object */

#define reaction_pending   MEM16(0x8006849a)	/* 0xffff = none */

#define fade_mode          MEMS16(0x80068764)	/* -1 idle, 0 swell (up then down), 1 rise, 2 fall */
#define fade_tick          MEMS16(0x80068784)	/* frames elapsed */
#define fade_len           MEMS16(0x80068780)	/* frames in total */
#define fade_target        MEM8(0x800687a9)
#define ambience_cur       MEM8(0x800687aa)	/* current level (also the object volume) */
#define fade_from          MEM8(0x800687a0)	/* level when the fade started */
#define fade_floor         MEM8(0x800687d8)	/* swell: level it falls back to; rise/fall: 0 */

/* 0x8002613c - release the queued reaction on the third beat of the bar. */
void reaction_dispatch(void)
{
	if (reaction_pending != 0xffff) {
		if (beat_counter % 4 == 2) {
			fn_80035060(0x17, reaction_pending, -1, -1, -1);
			reaction_pending = 0xffff;
		}
	}
}

/* 0x800261c4 - queue reaction `id` (replaces any pending one). */
void reaction_queue(u16 id)
{
	reaction_pending = id;
}

/* 0x8002673c - start the ambience pair at level 7 and clear the fader. */
void ambience_init(void)
{
	fade_floor = 7;
	fade_target = 7;
	ambience_cur = 7;
	fade_from = 7;
	fade_mode = -1;
	fade_len = 0;
	fade_tick = 0;
	fn_80035060(0x15, 0xc, 7, 0, -1);
	fn_80035060(0x16, 0xd, 0, 7, -1);
	fn_800353b0(0x15, 7, 0);
	fn_800353b0(0x16, 0, 7);
}

/* 0x800267ec - swell: rise to `target` over the first half of `frames`, then fall back to `floor`. */
void ambience_swell(u16 frames, u8 target, u8 floor)
{
	fade_mode = 0;
	fade_target = target;
	fade_floor = floor;
	fade_tick = 0;
	fade_len = frames;
	fade_from = ambience_cur;
}

/* 0x80026828 - rise from the current level to `target` over `frames`. */
void ambience_rise(u16 frames, u8 target)
{
	fade_mode = 1;
	fade_target = target;
	fade_floor = 0;
	fade_tick = 0;
	fade_len = frames;
	fade_from = ambience_cur;
}

/* 0x80026868 - fall from the current level toward 0 over `frames`; the fade ends early once the level is <= `target`. */
void ambience_fall(u16 frames, u8 target)
{
	fade_mode = 2;
	fade_target = target;
	fade_floor = 0;
	fade_tick = 0;
	fade_len = frames;
	fade_from = ambience_cur;
}

/*
 * 0x800268a8 - per-frame fader step (called by the mode updates).  Levels are
 * interpolated with a 0x1000 = 1.0 fraction and truncating division, matching
 * the original.  The fade ends (mode -1) when the frame count exceeds `len`, or
 * for rise / fall when the level has reached the target.
 */
void ambience_update(void)
{
	s32 t, len, frac, span, level;

	if (fade_mode == -1)
		return;
	fade_tick = fade_tick + 1;
	t = fade_tick;
	len = fade_len;
	if (len < t) {
		fade_mode = -1;
		return;
	}
	if (fade_mode == 1) {
		if (fade_target <= ambience_cur) {
			fade_mode = -1;
			return;
		}
		frac = (t << 12) / len;
		span = (s32)fade_target - (s32)fade_from;
		level = frac * span / 0x1000 + fade_from;
	} else if (fade_mode < 2) {
		s32 half;

		if (fade_mode != 0)
			return;
		half = (len - (len >> 31)) >> 1;
		if (half <= t) {
			/* falling half: from target back to the floor */
			level = (0x1000 - ((t - half) * 0x1000) / half) * ((s32)fade_target - (s32)fade_floor);
			level = level / 0x1000 + fade_floor;
			fn_800353b0(0x15, (s16)level, 0);
			fn_800353b0(0x16, 0, (s16)level);
			ambience_cur = (u8)level;
			return;
		}
		if (fade_target <= ambience_cur)
			return;
		frac = (t << 12) / len;
		span = (s32)fade_target - (s32)fade_from;
		level = frac * span / 0x1000 + fade_from;
	} else {
		if (fade_mode != 2)
			return;
		if (ambience_cur <= fade_target) {
			fade_mode = -1;
			return;
		}
		span = (s32)fade_from - (s32)fade_floor;
		frac = 0x1000 - (t << 12) / len;
		level = frac * span / 0x1000 + fade_floor;
	}
	fn_800353b0(0x15, (s16)level, 0);
	fn_800353b0(0x16, 0, (s16)level);
	ambience_cur = (u8)level;
}
