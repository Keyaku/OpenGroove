/* test_bottle_drops.c — KERY's bottle drops (scripts/stages/bottle.lua; f_801e3080 / f_801e36c0 / f_801e3388,
 * .claude/docs/decomp/overlay_stages.md "KERY's bottle"): one drop's step by hand, and a pour's cycle to its reset. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "KERY", "stages.bottle")) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	printf("test: one step (dt 2)\n");
	stage_script_do("T.d = { x = 0, y = 100, z = 0, vx = 8192, vz = 0, sx = 4, vy = 0x80, sz = 4, fade = 0xff, phase = 0, min = 3 }\n"
		"T.self.dead = 0; T.M.step(T.self, 1, T.d, 2) return 0", 0);
	/* x + (vx * sx * 4 >> 12), y + vy * dt + dt * dt * 2, the fade by 4, the phase by 0x400: shade sin(0x400) * fade */
	CHECK(stage_script_do("return T.d.x", -1) == 32, "x");
	CHECK(stage_script_do("return T.d.y", -1) == 364, "y");
	CHECK(stage_script_do("return T.d.vy", -1) == 0x78, "vy");
	CHECK(stage_script_do("return T.d.fade", -1) == 0xfb && stage_script_do("return T.d.shade", -1) == 0xfb, "the fade and the shade");
	CHECK(stage_script_do("return T.d.size", -1) == 0xfb / 3, "the size: fade / its floor");
	stage_script_do("T.d.y = -500; T.M.step(T.self, 1, T.d, 2) return 0", 0);
	CHECK(stage_script_do("return T.d.y", -1) == 0 && stage_script_do("return T.d.fade", -1) == 0 && stage_script_do("return T.self.dead", -1) == 1,
		"at the floor: flat, faded, a group-1 death");
	printf("test: a pour to its reset\n");
	stage_script_do("local s = T.self; s.rng = bust.math.rng(1); s.drops = { [0] = {}, [1] = {} }; s.count, s.dead, s.heading, s.flag = 0, 0, 0, 1\n"
		"s.teat = { 0, 3719, -2084 }; T.n, T.max = 0, 0\n"
		"while s.flag > 0 and T.n < 1000 do T.M.drops(s, 2); T.n = T.n + 1; if s.count > T.max then T.max = s.count end end return 0", 0);
	CHECK(stage_script_do("return T.max", -1) == 0x40, "the count stops at 0x40 (%d)", (int)stage_script_do("return T.max", -1));
	int const n = (int)stage_script_do("return T.n", -1);
	CHECK(n > 16 && n < 1000, "the pour ends (%d frames)", n);
	CHECK(stage_script_do("return T.self.count + T.self.dead", -1) == 0, "the counts cleared");
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
