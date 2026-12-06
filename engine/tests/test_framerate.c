/* test_framerate.c — the frame-rate independence.
 *
 * The game runs at the original's 50 frames a second whatever the render
 * rate is: the battle's beat clock counts *game* frames, and the render
 * rate only decides how often the picture is drawn. So a 120 Hz display
 * must not speed the music up.
 *
 * The platform's frame wait is the piece that has to get this right, so
 * the test drives it directly: a fake clock, and the number of game frames
 * each wait should return.
 */
#include <stdio.h>
#include <string.h>

#include "../src/game/beat.h"
#include "../src/util/bust_a_groove.h"
#include "../src/util/pace.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The frame wait is in the platform, which needs SDL. This test checks the
 * arithmetic the platform uses: the game frame count from a time delta. */
static int game_frames_from_ms(u64 const ms, u64 *last)
{
	u64 const game_period = 1000 / BUST_FRAME_RATE;
	int frames = 0;
	if (ms > *last) {
		frames = (int)((ms - *last) / game_period);
		*last += (u64)frames * game_period;
		if (*last > ms) {
			*last = ms;
		}
	}
	/* Never advance more than a second's worth in one go. */
	if (frames > (int)(1000 / game_period)) {
		frames = (int)(1000 / game_period);
	}
	return frames;
}

/* The draws over a second at `period_us` with `work_us` of work after each wait: how many fall in the second. */
static int draws_in_second(u64 const period_us, u64 const work_us)
{
	u64 now = 1, next = 0;
	int n = 0;
	for (;;) {
		next = bust_pace_next(next, now, period_us);
		if (next > now) {
			now = next;   /* the wait */
		}
		if (now > 2000000u) {
			return n;
		}
		if (now > 1000000u) {
			n++;   /* the second second: past the first wait */
		}
		now += work_us;
	}
}

int main(void)
{
	/* The draw pacing: the frame's work is inside the period (not added to it, which gives 44 draws at 50 Hz with 3 ms of work,
	 * fewer the heavier the screen), and 144 Hz is 144 draws, not a whole-millisecond 6 ms period's 166. */
	CHECK(draws_in_second(20000, 3000) == 50, "50 Hz with 3 ms of work: 50 draws (%d)", draws_in_second(20000, 3000));
	CHECK(draws_in_second(1000000 / 144, 5500) == 144, "144 Hz with 5.5 ms of work: 144 draws (%d)", draws_in_second(1000000 / 144, 5500));
	/* the clock going back (bust_platform_micros wrapped: counter * 1000000 overflowed every 5.1 hours of uptime): the next
	 * deadline is within a period of the new now, not hours away */
	CHECK(bust_pace_next(18000000000000000000u, 5000, 20000) <= 5000 + 20000, "a clock gone back waits at most a period");
	CHECK(draws_in_second(20000, 30000) >= 33, "work longer than a period: a draw per piece of work (%d)", draws_in_second(20000, 30000));
	/* At the original's rate, one game frame is 20 ms. */
	{
		u64 last = 0;
		int n = 0;
		/* 1000 ms of wall time at 50 Hz is 50 game frames. */
		for (u64 t = 20; t <= 1000; t += 20) {
			n += game_frames_from_ms(t, &last);
		}
		CHECK(n == 50, "a second at 50 Hz is 50 game frames (got %d)", n);
	}
	/* At 120 Hz, the render frames come three times as often, but the
	 * game frames are unchanged. */
	{
		u64 last = 0;
		int n = 0;
		for (u64 t = 8; t <= 1000; t += 8) {
			n += game_frames_from_ms(t, &last);
		}
		CHECK(n == 50, "a second at 120 Hz is still 50 game frames (got %d)", n);
	}
	/* At 240 Hz, likewise. */
	{
		u64 last = 0;
		int n = 0;
		for (u64 t = 4; t <= 1000; t += 4) {
			n += game_frames_from_ms(t, &last);
		}
		CHECK(n == 50, "a second at 240 Hz is still 50 game frames (got %d)", n);
	}
	/* Uncapped: the time still decides how many game frames passed. */
	{
		u64 last = 0;
		int n = 0;
		for (u64 t = 1; t <= 1000; t += 1) {
			n += game_frames_from_ms(t, &last);
		}
		CHECK(n == 50, "a second uncapped is still 50 game frames (got %d)", n);
	}
	/* The beat clock's bar length does not depend on the render rate: the
	 * clock counts ticks, and a tick is a tick. */
	{
		bust_beat_clock c;
		bust_beat_start(&c, 256);
		/* A bar is 256/3 ticks, so 86 ticks is a bar and 344 ticks
		 * is four. The count is of the *returns*, which mark a
		 * bar turning over. */
		int bars = 0;
		for (int i = 0; i < 86 * 4; i++) {
			if (bust_beat_tick(&c)) {
				bars++;
			}
		}
		CHECK(bars == 4, "344 ticks is four bars (got %d)", bars);
	}
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
