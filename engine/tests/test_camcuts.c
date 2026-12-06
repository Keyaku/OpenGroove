/* test_camcuts.c — the engine's own camera cuts (game/camcuts.h): 21 generic sections and an intro in the director's block
 * list, each section's count and flags, its eye within the original's distances of its target and above the floor, and
 * consecutive records close enough for a smooth path; the finale's timeline timed on the beats. Needs no game data. */
#include <math.h>
#include <stdio.h>

#include "../src/format/formats.h"
#include "../src/game/camcuts.h"
#include "../src/game/camdir.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void check_list(u8 const *const list, size_t const size, int const want, char const *const what)
{
	u8 const *sec[32];
	int const n = block_list_ptrs(list, size, sec, 32);
	CHECK(list && n == want, "%s: %d sections (want %d)", what, n, want);
	for (int i = 0; i < n; i++) {
		int const count = rd16(sec[i]), flags = rd16(sec[i] + 2);
		CHECK(count >= 60 && count <= 240 && flags == 0x4000, "%s %d: %d records, flags %#x", what, i, count, flags);
		f64 worst_step = 0, dmin = 1e9, dmax = 0;
		s16 prev[3] = { 0, 0, 0 };
		bool floor_ok = true;
		for (int k = 0; k < count; k++) {
			u8 const *const r = sec[i] + 4 + 12 * k;
			s16 const e[3] = { (s16)rd16(r), (s16)rd16(r + 2), (s16)rd16(r + 4) }, t[3] = { (s16)rd16(r + 6), (s16)rd16(r + 8), (s16)rd16(r + 10) };
			f64 const d = sqrt((f64)(e[0] - t[0]) * (e[0] - t[0]) + (f64)(e[1] - t[1]) * (e[1] - t[1]) + (f64)(e[2] - t[2]) * (e[2] - t[2]));
			if (d < dmin) {
				dmin = d;
			}
			if (d > dmax) {
				dmax = d;
			}
			if (e[1] > -100) {
				floor_ok = false;
			}
			if (k) {
				f64 const st = sqrt((f64)(e[0] - prev[0]) * (e[0] - prev[0]) + (f64)(e[1] - prev[1]) * (e[1] - prev[1]) + (f64)(e[2] - prev[2]) * (e[2] - prev[2]));
				if (st > worst_step) {
					worst_step = st;
				}
			}
			for (int c = 0; c < 3; c++) {
				prev[c] = e[c];
			}
		}
		CHECK(dmin >= 1000 && dmax <= 7000, "%s %d: the eye %.0f..%.0f from its target", what, i, dmin, dmax);
		CHECK(floor_ok, "%s %d: the eye stays above the floor", what, i);
		CHECK(worst_step < 120, "%s %d: a step of %.0f between records", what, i, worst_step);
	}
}

int main(void)
{
	size_t gs = 0, is = 0;
	u8 const *g = bust_camcuts_generic(&gs), *in = bust_camcuts_intro(&is);
	printf("test: the generic cuts\n");
	check_list(g, gs, BUST_CAMCUTS_GENERIC, "generic");
	printf("test: the intro\n");
	check_list(in, is, 1, "intro");
	CHECK(bust_camcuts_generic(&gs) == g, "built once");
	printf("test: the finale's timeline on the beats\n");
	{
		static bust_camdir c;
		bust_camdir_beat_timeline(&c, 16 * 24);   /* 24 ticks a beat */
		bool rising = true;
		for (int i = 1; i < BUST_CAM_TL_ENTRIES; i++) {
			rising &= c.tl_tab[i] >= c.tl_tab[i - 1];
		}
		CHECK(c.tl_tab[0] == 96 && c.tl_tab[4] == 120 && c.tl_tab[32] == 96 + 8 * 24 && rising,
			"four beats in, a quarter beat a step, two bars a section (%d %d %d)", c.tl_tab[0], c.tl_tab[4], c.tl_tab[32]);
		bust_camdir_beat_timeline(&c, 0);
		CHECK(c.tl_tab[0] > 0 && c.tl_tab[1] > c.tl_tab[0], "no tempo: a usable default");
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
