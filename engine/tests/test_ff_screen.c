/* test_ff_screen.c — a chip's screen of buffers changed at its blanks (gfx/ff_screen.h) over a screen made here: a clock
 * that every call moves on, a blank every PERIOD of it, and a system's wait that comes back a blank late when it is
 * called in its own last moment before one. Also a corner's place (gfx/ff_place.h). */
#include <stdio.h>
#include <string.h>

#include "../src/gfx/ff_place.h"
#include "../src/gfx/ff_screen.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum {
	PERIOD = 16683,   /* a 59.94 Hz screen's, in microseconds */
	LINES = 286,
	NEAR_LINES = 24,  /* 1400 microseconds */
	NEAR_US = 1700,
	CALL_US = 3,      /* a call of the system's */
	LATE_US = 115,    /* a wait called this near the next blank comes back at the one after */
	WAKE_US = 20,     /* a wait comes back this long after its blank began */
	BLANKS = 256
};

typedef struct {
	u64 us;
	u32 shown;        /* the buffer on the screen */
	u32 next;         /* the one set for the next blank */
	bool has_next;
	u32 passed;       /* the blanks worked through */
	u32 at[BLANKS];   /* the buffer the screen showed from each blank */
	int waits, sets;
} sim;

/* The blanks that began by now: each takes the buffer set for it. */
static void pass(sim *const m)
{
	u32 const now = (u32)(m->us / PERIOD);
	while (m->passed < now) {
		m->passed++;
		if (m->has_next) {
			m->shown = m->next;
			m->has_next = false;
		}
		if (m->passed < BLANKS) {
			m->at[m->passed] = m->shown;
		}
	}
}

static u32 sim_count(void *const self)
{
	sim *const m = self;
	m->us += CALL_US;
	pass(m);
	return m->passed;
}

static void sim_wait(void *const self)
{
	sim *const m = self;
	u64 const blank = m->us / PERIOD + (PERIOD - m->us % PERIOD <= LATE_US ? 2 : 1);
	m->us = blank * PERIOD + WAKE_US;
	m->waits++;
	pass(m);
}

static void sim_set(void *const self, u32 const buffer)
{
	sim *const m = self;
	m->us += CALL_US;
	pass(m);
	m->next = buffer;
	m->has_next = true;
	m->sets++;
}

static int sim_line(void *const self)
{
	sim *const m = self;
	m->us += CALL_US;
	return (int)(m->us % PERIOD * LINES / PERIOD);
}

static u32 sim_micros(void *const self)
{
	sim *const m = self;
	m->us += CALL_US;
	return (u32)m->us;
}

/* A screen at `us`, showing buffer `on`; `watched`: the driver gives the line and the clock. */
static void start(sim *const m, bust_ff_screen *const s, u64 const us, u32 const on, bool const watched, u32 const near_us)
{
	memset(m, 0, sizeof *m);
	m->us = us;
	m->shown = on;
	m->passed = (u32)(us / PERIOD);
	bust_ff_screen_calls const calls = { .self = m, .count = sim_count, .wait = sim_wait, .set = sim_set, .line = watched ? sim_line : NULL,
		.micros = sim_micros, .lines = LINES, .near_lines = NEAR_LINES, .near_us = near_us };
	bust_ff_screen_init(s, &calls, on);
}

/* The wait for the next blank from `before` microseconds ahead of blank 6: the blank it comes back in, the system's
 * waits it made. */
static u32 wait_from(u32 const before, bool const watched, u32 const near_us, int *const waits)
{
	sim m;
	bust_ff_screen s;
	start(&m, &s, (u64)6 * PERIOD - before, 0, watched, near_us);
	CHECK(bust_ff_screen_advance(&s) == 5, "the count %u microseconds before blank 6", (unsigned)before);
	bust_ff_screen_next_blank(&s);
	*waits = m.waits;
	return (u32)(m.us / PERIOD);
}

static void test_wait(void)
{
	int waits = 0;
	CHECK(wait_from(12000, true, NEAR_US, &waits) == 6 && waits == 1, "a wait early in the frame is the system's, to the next blank");
	CHECK(wait_from(1500, true, NEAR_US, &waits) == 6 && waits == 1, "a wait before the screen's last lines is the system's");
	CHECK(wait_from(60, false, NEAR_US, &waits) == 7 && waits == 1, "the system's wait in its last moment passes over a blank");
	CHECK(wait_from(60, true, NEAR_US, &waits) == 6 && waits == 0, "watched, the same wait comes back at the next blank");
	CHECK(wait_from(1200, true, NEAR_US, &waits) == 6 && waits == 0, "the screen's last lines are watched through");
	CHECK(wait_from(1200, true, 200, &waits) == 6 && waits == 1, "a watch that ran its time ends in the system's wait");

	/* a blank that began since the count was last read is the one waited for */
	sim m;
	bust_ff_screen s;
	start(&m, &s, (u64)6 * PERIOD - 3000, 0, true, NEAR_US);
	(void)bust_ff_screen_advance(&s);
	m.us += 4000;
	u64 const t0 = m.us;
	bust_ff_screen_next_blank(&s);
	CHECK(m.waits == 0 && m.us - t0 < 50, "a blank begun since the last look: no wait");
	CHECK(bust_ff_screen_advance(&s) == 6 && s.seen == 6, "the count read and kept");
	bust_ff_screen_wait(&s);
	CHECK(m.waits == 1 && s.seen == 7, "a wait and the buffers moved on");
}

static void test_queue(void)
{
	static u32 const frames[3] = { 0, 1, 2 };
	sim m;
	bust_ff_screen s;
	u32 ups[BUST_FF_SCREEN_UPS];
	start(&m, &s, (u64)10 * PERIOD + 1000, 0, true, NEAR_US);
	CHECK(bust_ff_screen_draw(&s, frames, 3, 1) == 2 && m.waits == 0, "a buffer that is neither shown nor kept, at once");
	bust_ff_screen_enqueue(&s, 2, 1);
	CHECK(m.sets == 1 && m.next == 2 && s.pending == 2 && s.pending_blank == 11 && bust_ff_screen_holds(&s, 2), "a finished frame is set for the next blank");
	CHECK(bust_ff_screen_shows(&s, ups, BUST_FF_SCREEN_UPS) == 0, "nothing went up yet");
	CHECK(bust_ff_screen_draw(&s, frames, 3, 2) == 1 && m.waits == 0, "the third buffer while the second waits for its blank");
	bust_ff_screen_enqueue(&s, 1, 1);
	CHECK(m.sets == 1 && s.ready == 1 && s.ready_due == 12 && m.waits == 0, "a second finished frame stands behind the pending one");
	CHECK(bust_ff_screen_draw(&s, frames, 3, 1) == 0 && m.waits == 1 && s.seen == 11, "every buffer taken: the next blank frees one");
	CHECK(s.on == 2 && s.pending == 1 && s.pending_blank == 12 && m.sets == 2, "the pending one is up and the ready one set");
	bust_ff_screen_enqueue(&s, 0, 2);
	CHECK(s.ready == 0 && s.ready_due == 14, "a frame due two blanks after the one before it");
	bust_ff_screen_drain(&s);
	CHECK(s.seen == 14 && s.on == 0 && s.pending == BUST_FF_NO_BUFFER && s.ready == BUST_FF_NO_BUFFER, "drained at the last one's blank");
	CHECK(m.at[11] == 2 && m.at[12] == 1 && m.at[13] == 1 && m.at[14] == 0, "the screen showed each from its blank: %u %u %u %u", (unsigned)m.at[11],
		(unsigned)m.at[12], (unsigned)m.at[13], (unsigned)m.at[14]);
	CHECK(bust_ff_screen_shows(&s, ups, 2) == 2 && ups[0] == 11 && ups[1] == 12, "the blanks the first two went up at");
	CHECK(bust_ff_screen_shows(&s, ups, BUST_FF_SCREEN_UPS) == 1 && ups[0] == 14 && bust_ff_screen_shows(&s, ups, 1) == 0, "and the third's, once");

	/* a third finished frame waits for the second's turn */
	int const waits = m.waits;
	bust_ff_screen_enqueue(&s, 1, 1);
	bust_ff_screen_enqueue(&s, 2, 1);
	CHECK(m.waits == waits && s.seen == 14, "two frames handed over inside one blank");
	bust_ff_screen_enqueue(&s, 0, 1);
	CHECK(m.waits == waits + 1 && s.seen == 15 && s.on == 1 && s.pending == 2 && s.ready == 0, "the third waited a blank");
	bust_ff_screen_drain(&s);
	CHECK(s.seen == 17 && m.at[15] == 1 && m.at[16] == 2 && m.at[17] == 0, "a blank each");

	/* nobody asks: the newest blanks are kept */
	for (u32 i = 0; i < 12; i++) {
		bust_ff_screen_enqueue(&s, i % 3, 1);
		bust_ff_screen_drain(&s);
	}
	CHECK(bust_ff_screen_shows(&s, ups, BUST_FF_SCREEN_UPS) == BUST_FF_SCREEN_UPS && ups[0] == 22 && ups[BUST_FF_SCREEN_UPS - 1] == 29,
		"the last eight blanks: %u to %u", (unsigned)ups[0], (unsigned)ups[BUST_FF_SCREEN_UPS - 1]);
}

static void test_unpaced(void)
{
	static u32 const frames[2] = { 0, 1 };
	sim m;
	bust_ff_screen s;
	start(&m, &s, (u64)20 * PERIOD + 500, 0, true, NEAR_US);
	bust_ff_screen_put(&s, 1);
	CHECK(m.sets == 1 && s.pending == 1 && s.pending_blank == 21 && s.unpaced && m.waits == 0, "a frame put up without a wait");
	CHECK(bust_ff_screen_draw(&s, frames, 2, 1) == 0 && m.waits == 0, "the next is drawn in the buffer on the screen");
	bust_ff_screen_put(&s, 0);
	CHECK(m.sets == 2 && m.next == 0 && s.pending == 0 && m.waits == 0, "a second one takes the place of the one that waited");
	CHECK(bust_ff_screen_draw(&s, frames, 2, 0) == 1 && m.waits == 0, "the buffer that never went up is free");
	bust_ff_screen_drain(&s);
	CHECK(s.seen == 21 && m.at[21] == 0, "the last one put is the one shown");
	/* a buffer on the screen that is not a frame's (a picture's) is not drawn into */
	bust_ff_screen_put(&s, 7);
	bust_ff_screen_drain(&s);
	CHECK(s.on == 7 && s.seen == 22, "a picture's buffer up");
	bust_ff_screen_put(&s, 1);
	CHECK(bust_ff_screen_draw(&s, frames, 2, 1) == 0 && m.waits == 2, "a frame's buffer at once");
	bust_ff_screen_enqueue(&s, 0, 1);
	CHECK(!s.unpaced, "a paced frame ends it");
	int const before = m.waits;
	CHECK(bust_ff_screen_draw(&s, frames, 2, 0) == 1 && m.waits > before, "paced, a taken buffer is waited for");
}

/* The place bust_ff_place gives, in whole numbers: the floor of c * scale + 0.5, moved, over the steps a pixel. */
static f32 place_slow(f64 const c, f64 const scale, s32 const off)
{
	f64 const f = (f64)(f32)((f32)c * (f32)scale + 0.5f);
	s64 i = (s64)f;
	if ((f64)i > f) {
		i--;
	}
	return (f32)(i + off) / 16.0f;
}

static void test_place(void)
{
	CHECK(bust_ff_place(10.0f, 16.0f, 0) == 10.0f && bust_ff_place(10.03f, 16.0f, 0) == 10.0f && bust_ff_place(10.04f, 16.0f, 0) == 10.0625f,
		"a corner goes to the nearest step");
	CHECK(bust_ff_place(-0.03f, 16.0f, 0) == 0.0f && bust_ff_place(-0.04f, 16.0f, 0) == -0.0625f && bust_ff_place(-3.0f, 16.0f, 8) == -2.5f,
		"left of the frame as right of it, and moved by whole steps");
	int wrong = 0;
	u32 seed = 12345;
	for (int i = 0; i < 200000; i++) {
		seed = seed * 1664525u + 1013904223u;
		f32 const c = (f32)(s32)(seed >> 8) / 4096.0f - 2048.0f;
		seed = seed * 1664525u + 1013904223u;
		f32 const scale = (f32)(seed >> 20) / 256.0f;
		s32 const off = (s32)(seed & 0x3ff) - 512;
		wrong += bust_ff_place(c, scale, off) != place_slow(c, scale, off);
	}
	CHECK(wrong == 0, "%d of 200000 places differ from the whole-number sum", wrong);

	static bust_ff_places p;
	f32 const wx = 480.0f / 512.0f, wy = 272.0f / 240.0f, sx = 15.0f, sy = 18.133333f;
	bust_ff_places_for(&p, wx, wy, sx, sy, 24, -7);
	wrong = 0;
	for (s32 v = -1200; v <= 1200; v++) {
		wrong += bust_ff_places_x(&p, v) != bust_ff_place((f32)v * wx, sx, 24);
		wrong += bust_ff_places_y(&p, v) != bust_ff_place((f32)v * wy, sy, -7);
	}
	CHECK(wrong == 0, "%d whole pixels' places differ from the corner's, inside the table and past it", wrong);
	f32 const kept = p.x[300];
	bust_ff_places_for(&p, wx, wy, sx, sy, 24, -7);
	CHECK(p.x[300] == kept, "the same space: the table as it was");
	bust_ff_places_for(&p, wx, wy, sx, sy, 40, -7);
	CHECK(p.x[300] == kept + 1.0f && bust_ff_places_x(&p, 2000) == bust_ff_place(2000.0f * wx, sx, 40), "another place: made again");
}

int main(void)
{
	test_wait();
	test_queue();
	test_unpaced();
	test_place();
	printf(failures ? "%d FAILED\n" : "all ok\n", failures);
	return failures != 0;
}
