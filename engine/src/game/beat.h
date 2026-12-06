/* beat.h — the battle's beat clock.
 *
 * The original is PAL: a vblank tick is 20 ms, and the boot-registered
 * callback at 0x8001dda8 increments a frame counter at 0x80097ac0 once per
 * tick. The battle's beat table is built at song start by uniform
 * interpolation over that counter:
 *
 *     entry[i] = start + round(i * total_ticks / beat_count)
 *
 * and the table's step is M/N ticks per beat, which comes from the stage's
 * own chart header. **The step is per stage**, from 21.32 to 28.73 ticks:
 * 104.4 to 140.7 BPM, a bar of 1.706 to 2.298 s. The music agrees - the
 * song a stage plays has that stage's beat.
 *
 * The bar is four beats (the confirm gate fires on every fourth phase
 * unit).
 *
 * The RE is in the parent repo's .claude/docs/mechanics/Timing.md.
 */
#ifndef BUST_GAME_BEAT_H
#define BUST_GAME_BEAT_H

#include "../util/bust_a_groove.h"
#include "region.h"

/* The rate the *game* runs at, in game frames (vblank ticks) a second: the edition's console vblank (game/region.h),
 * 49.7468 on the PAL disc, 59.8173 on the NTSC-U one, and the battle's beat clock counts those frames. One clock for both
 * editions: only the console's video timing differs. The *render* rate is separate - the game is frame-rate independent,
 * so it can be drawn at whatever the display does. (BUST_FRAME_RATE is the nominal 50 / 60 the render settings name.) */
#define BUST_TICK_HZ (bust_region_vblank_hz())
#define BUST_FRAME_RATE (bust_region_hz())

/* The chart's tick is the vblank's, so a chart's ticks are seconds at BUST_TICK_HZ (the NTSC-U charts carry the same songs
 * in 60 Hz-class ticks, .claude/docs/decomp/ntsc.md). The chart's M/N is the song's tempo at that rate.
 *
 * The tick is the console's vblank, 20.1018 ms on PAL, not an exact 20 ms: a measurement resolves the beat to about
 * 0.5 % only, a fit of the beat grid over whole songs settles it (.claude/docs/mechanics/Timing.md "The tick rate"). */
#define BUST_TICKS_PER_SECOND BUST_TICK_HZ

/* The default beat interval, in ticks, for a clock with no chart: the
 * fraction the fast stages carry (64/3 at 50 Hz; the same time at 60 Hz is 128/5). */
#define BUST_TICKS_PER_BEAT_NUM (bust_region_is_ntsc() ? 128 : 64)
#define BUST_TICKS_PER_BEAT_DEN (bust_region_is_ntsc() ? 5 : 3)

/* A bar is four beats. */
enum { BUST_BEATS_PER_BAR = 4 };

/* The ticks in a bar, as a fraction: 256/3 (512/5 at 60 Hz). */
#define BUST_TICKS_PER_BAR_NUM (BUST_BEATS_PER_BAR * BUST_TICKS_PER_BEAT_NUM)
#define BUST_TICKS_PER_BAR_DEN BUST_TICKS_PER_BEAT_DEN

/* The clock. */
typedef struct {
	u32 tick;        /* the vblank tick counter */
	u32 phase;       /* onsets passed (beat_counter 0x80068498): beat_times[phase] is the next onset */
	u32 start_tick;  /* the first beat's tick */
	u32 total_ticks; /* the tick span of the song */
	u32 beats;       /* the number of beats in the song */
	u32 threshold;   /* the next phase the confirm gate is armed for */
	bool gate;       /* the confirm gate's pulse, for one frame */
	u32 loop;        /* the port's Tutorial: > 0, the beats repeat every `loop` beats without end (bust_beat_set_loop) */
} bust_beat_clock;

/* The clock's bar length, in seconds. A clock with no chart uses the
 * default 256/3 ticks. */
f64 bust_beat_bar_seconds_of(bust_beat_clock const *c);

/* Starts the clock. `beats` is the number of beats in the song; the bar
 * count is beats / 4. The step is the default 64/3 ticks per beat. */
void bust_beat_start(bust_beat_clock *c, u32 beats);

/* Starts the clock on a stage's chart, which carries the song's own tempo:
 * the step is M/N ticks per beat. */
void bust_beat_start_stage(bust_beat_clock *c, int stage);

/* The port's endless clock (the Tutorial's first part): the song's whole bars repeat, beat `loop + k` one loop's ticks after
 * beat k, and the counter runs on past `beats`. Off with `on` false. */
void bust_beat_set_loop(bust_beat_clock *c, bool on);
/* The loop's length in ticks (0 without one): from the first beat's onset to the onset `loop` beats later. */
u32 bust_beat_loop_ticks(bust_beat_clock const *c);
/* Advances the clock by one vblank tick. Returns true when the beat turned
 * over (the new bar's first beat). */
bool bust_beat_tick(bust_beat_clock *c);

/* The bar the clock is in. */
int bust_beat_bar(bust_beat_clock const *c);

/* The beat within the bar, 0..3. */
int bust_beat_in_bar(bust_beat_clock const *c);

/* The ticks since the current beat's onset. */
u32 bust_beat_sub_tick(bust_beat_clock const *c);

/* The tick the next confirm pulse comes on: the delay past the onset of the beat it is armed for, on the first even tick
 * (bust_beat_tick). */
u32 bust_beat_next_confirm(bust_beat_clock const *c);

/* The time of a beat's onset, in ticks: the original's table, beats 0 .. N on the song's span, the BUST_BEAT_TABLE_TAIL
 * after them at the first beat's spacing, 0 past those. */
enum { BUST_BEAT_TABLE_TAIL = 6 };
u32 bust_beat_time(bust_beat_clock const *c, u32 beat);

/* Whether the confirm gate should fire this frame: the fourth beat of a
 * bar, at least 5 ticks past its onset. The gate is a one-frame pulse. */
bool bust_beat_confirm(bust_beat_clock const *c);

/* The bar's length in seconds. */
f64 bust_beat_bar_seconds(void);

#endif
