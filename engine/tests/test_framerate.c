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

/* The platform's game clock (util/pace.h bust_pace_game_frames) at a 20 ms frame: the game frames passed by `ms`. The
 * clock starts at its first call (ms 0). */
static int game_frames_from_ms(u64 const ms, f64 *const last)
{
	f32 frac;
	return bust_pace_game_frames(last, 1000 + ms * 1000, 20000.0, &frac);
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

/* The pictures in a second of a loop paced at `period_us` that draws every other pass: the drawn pass works `draw_us` and
 * then waits for the screen's next blank (`blank_us` apart), the other works 3 ms. */
static int pictures_in_second(u64 const period_us, u64 const blank_us, u64 const draw_us)
{
	u64 now = 1, next = 0;
	int n = 0;
	for (u32 pass = 0;; pass++) {
		next = bust_pace_next(next, now, period_us);
		if (next > now) {
			now = next;
		}
		if (now > 3000000u) {
			return n;
		}
		if (pass & 1) {
			now = ((now + draw_us) / blank_us + 1) * blank_us;
			n += now > 2000000u && now <= 3000000u;
		} else {
			now += 3000;
		}
	}
}

/* The most ticks a picture's two passes ran over a hundred seconds of a loop paced by a 59.94 Hz screen's blanks: a pass
 * of ticks right after a show, then the drawn one right after it, shown two blanks after the last. The first pass's work
 * is 1.5 ms, 1 ms a tick and 8 ms for each even one (a heavy stage's game frame with an attack in flight). `at_blank`:
 * both passes read the clock as of the show's blank; else each at its own time. `*total` is every tick run. */
static int picture_ticks_max(bool const at_blank, int *const total)
{
	f64 const period = 1e6 / BUST_TICK_HZ;
	f64 last = 0.0;
	f32 frac;
	int most = 0, tick = 0;
	*total = 0;
	for (u64 blank = 16683; blank < 100000000u; blank += 2 * 16683) {
		int const first = bust_pace_game_frames(&last, blank, period, &frac);
		int const even = (tick + first) / 2 - tick / 2;
		u64 const second_at = blank + 1500 + 1000 * (u64)first + 8000 * (u64)even;
		int const second = bust_pace_game_frames(&last, at_blank ? blank : second_at, period, &frac);
		tick += first + second;
		most = first + second > most ? first + second : most;
	}
	*total = tick;
	return most;
}

/* A loop paced by a 59.94 Hz screen's blanks in slots (bust_pace_slot_begin): each picture is `passes` passes, the last
 * one drawn in work[i % n] microseconds and the others 2 ms of ticks. `queued`: the driver puts a finished picture up by
 * itself, at the first blank after it and `passes` blanks after the one before it at the soonest; else the loop waits
 * for that blank. Returns how many of `count` pictures went up more than `passes` blanks after the one before; *held is
 * how many times a queueing driver would have made the loop wait: for a second finished picture's turn, or for one of
 * its three buffers to leave the screen. */
static int late_pictures(bool const queued, u32 const passes, u64 const *const work, int const n, int const count, int *const held)
{
	u64 const blank = 16683;
	u64 t = 5 * blank;
	u32 anchor = 0, slot = 0, up1 = 4, up2 = 3;   /* the blanks the last picture and the one before went up at */
	int late = 0;
	*held = 0;
	for (int i = 0; i < count; i++) {
		for (u32 pass = 1; pass <= passes; pass++) {
			u32 const begin = bust_pace_slot_begin(anchor, slot, pass, 1);
			if ((s32)((u32)(t / blank) - begin) < 0) {
				t = (u64)begin * blank;
			}
			if (pass == 1) {
				anchor = (u32)(t / blank);
			}
			if (pass < passes) {
				t += 2000;
				continue;
			}
			if (queued && (u32)(t / blank) < up2) {   /* the third buffer back is on the screen until the one after it is up */
				t = (u64)up2 * blank;
				(*held)++;
			}
			t += work[i % n];
		}
		u32 now = (u32)(t / blank);
		if (queued && now + 1 < up1) {   /* the picture before still waits to be set for its blank */
			now = up1 - 1;
			t = (u64)now * blank;
			(*held)++;
		}
		u32 const due = up1 + passes, up = due > now + 1 ? due : now + 1;
		late += i >= 2 && up - up1 > passes;
		up2 = up1;
		up1 = up;
		slot = passes;
		if (!queued) {
			t = (u64)up * blank;   /* the show comes back at the picture's blank */
		}
	}
	return late;
}

int main(void)
{
	/* The screen's blanks as the clock, a picture a blank (16.68 ms). Work that fits: every picture on its blank, waited
	 * for or queued. Work a little over a blank: waited for, every picture takes two blanks; queued, the passes follow
	 * each other and one picture in some seventy is a blank late. Long and short passes that fit on average: queued,
	 * the first long one is late and the rest borrow from the short ones. A queueing driver never holds the loop. */
	{
		int held = 0;
		u64 const fits[] = { 14000 }, over[] = { 16900 }, mixed[] = { 18000, 14000 }, spike[] = { 14000, 14000, 14000, 14000, 40000, 14000, 14000, 14000 };
		CHECK(late_pictures(false, 1, fits, 1, 600, &held) == 0, "14 ms of work, waited for: no late picture");
		CHECK(late_pictures(true, 1, fits, 1, 600, &held) == 0 && held == 0, "14 ms of work, queued: no late picture (held %d)", held);
		int const waited_over = late_pictures(false, 1, over, 1, 600, &held), queued_over = late_pictures(true, 1, over, 1, 600, &held);
		CHECK(waited_over == 598, "16.9 ms of work, waited for: every picture two blanks (%d of 598)", waited_over);
		CHECK(queued_over >= 6 && queued_over <= 9 && held == 0, "16.9 ms of work, queued: a late picture in seventy (%d, held %d)", queued_over, held);
		int const waited_mixed = late_pictures(false, 1, mixed, 2, 600, &held), queued_mixed = late_pictures(true, 1, mixed, 2, 600, &held);
		CHECK(waited_mixed == 299, "18 and 14 ms in turn, waited for: every long one late (%d)", waited_mixed);
		CHECK(queued_mixed <= 1 && held == 0, "18 and 14 ms in turn, queued: the first long one late at the most (%d, held %d)", queued_mixed, held);
		int const queued_spike = late_pictures(true, 1, spike, 8, 8, &held);
		CHECK(queued_spike == 1 && held == 0, "one pass of 40 ms among 14s, queued: one late picture (%d, held %d)", queued_spike, held);
		/* a picture every other pass (two blanks): a drawn pass of up to its two blanks less the first pass, either way */
		u64 const two[] = { 26000 }, two_mixed[] = { 34000, 20000 };
		CHECK(late_pictures(false, 2, two, 1, 300, &held) == 0, "two passes of 2 and 26 ms, waited for: a picture every two blanks");
		CHECK(late_pictures(true, 2, two, 1, 300, &held) == 0 && held == 0, "two passes of 2 and 26 ms, queued: a picture every two blanks (held %d)", held);
		int const waited_two = late_pictures(false, 2, two_mixed, 2, 300, &held), queued_two = late_pictures(true, 2, two_mixed, 2, 300, &held);
		CHECK(waited_two == 149, "drawn passes of 34 and 20 ms in turn, waited for: every long one late (%d)", waited_two);
		CHECK(queued_two <= 1 && held == 0, "drawn passes of 34 and 20 ms in turn, queued: one late at the most (%d, held %d)", queued_two, held);
	}
	/* the time of a blank the loop did not wait for: counted on from the last one it did, never ahead of now nor a
	 * period behind */
	CHECK(bust_pace_blank_time(0, 3, 100, 1250) == 1250, "no blank waited for yet: now");
	CHECK(bust_pace_blank_time(1000, 2, 100, 1250) == 1200, "two blanks on from the last one waited for");
	CHECK(bust_pace_blank_time(1000, 4, 100, 1250) == 1250, "a count ahead of the clock: now");
	CHECK(bust_pace_blank_time(1000, 0, 100, 1350) == 1300, "a count that fell behind: the last whole period before now");
	/* a picture's two passes, run back to back after a blank: read at each pass's own time the clock gives some pictures
	 * three ticks (the drawn pass's count follows the first's work), two game frames in one picture; read at the blank,
	 * never more than two, and as many over the hundred seconds */
	{
		int own_total = 0, blank_total = 0;
		int const own = picture_ticks_max(false, &own_total), at_blank = picture_ticks_max(true, &blank_total);
		CHECK(own == 3, "passes reading the clock at their own times: a picture of three ticks (%d)", own);
		CHECK(at_blank == 2, "passes reading the clock at the blank: two ticks a picture at the most (%d)", at_blank);
		CHECK(blank_total >= own_total - 1 && blank_total <= own_total, "the same ticks over a hundred seconds (%d, %d)", blank_total, own_total);
	}
	/* a drawn pass longer than a period still shows a picture every two blanks, as long as the two passes fit them */
	for (u64 w = 4000; w <= 28000; w += 4000) {
		int const n = pictures_in_second(16667, 16683, w);
		CHECK(n >= 29 && n <= 30, "every other pass drawn in %u us: 30 pictures a second (%d)", (unsigned)w, n);
	}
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
		f64 last = 0.0;
		game_frames_from_ms(0, &last);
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
		f64 last = 0.0;
		game_frames_from_ms(0, &last);
		int n = 0;
		for (u64 t = 8; t <= 1000; t += 8) {
			n += game_frames_from_ms(t, &last);
		}
		CHECK(n == 50, "a second at 120 Hz is still 50 game frames (got %d)", n);
	}
	/* At 240 Hz, likewise. */
	{
		f64 last = 0.0;
		game_frames_from_ms(0, &last);
		int n = 0;
		for (u64 t = 4; t <= 1000; t += 4) {
			n += game_frames_from_ms(t, &last);
		}
		CHECK(n == 50, "a second at 240 Hz is still 50 game frames (got %d)", n);
	}
	/* Uncapped: the time still decides how many game frames passed. */
	{
		f64 last = 0.0;
		game_frames_from_ms(0, &last);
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
