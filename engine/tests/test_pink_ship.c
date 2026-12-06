/* test_pink_ship.c — PINK's ship sequence (scripts/stages/ship.lua with PINK's parameters, ST_PINK 0x801e2980): idle at
 * tier 0, the first sequence at tier 1 (rise, hold with a shake, fall), the second after tier 2 with the beams 60 frames into
 * its hold, the tractor line, the sparks. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "PINK", "stages.ship")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("T.M.init(T.self, {}) S_t = 0 return 0");
	printf("test: idle\n");
	DO("for f = 1, 50 do T.M.step(T.self, 0, 2, S_t) S_t = S_t + 2 end return 0");
	CHECK(DO("local s = T.self return s.state == 0 and s.scale == 0x1000 and T.M.beam_len(s) == 0"), "idle");
	CHECK(DO("return T.self.speed") == 0x1000, "the spin reaches 0x1000");
	printf("test: the first sequence\n");
	CHECK(DO("local s, mx, sh = T.self, 0, false for f = 1, 0x60 do T.M.step(s, 1, 2, S_t) S_t = S_t + 2 "
		"if s.scale > mx then mx = s.scale end if s.shake > 0 then sh = true end end return s.state == 2 and mx > 0x1000 + 0x800 and sh"),
		"first: the rise, the hold with a shake");
	printf("test: the second sequence and the beams\n");
	CHECK(DO("local s, b = T.self, false for f = 1, 0x200 do T.M.step(s, 2, 2, S_t) S_t = S_t + 2 if T.M.beam_len(s) > 0 then b = true end end "
		"return s.seen2 and s.state == 4 and b"), "second: the beams");
	CHECK(DO("return T.self.scale") == 0x1000, "back to scale 1");
	printf("test: the tractor line\n");
	CHECK(DO("local i = { beam = 0, scale = 0x1000, tdx = 0, tdy = 0 } local pt = T.M.tractor_points(i, { 100, -200, 300 }) "
		"return pt[0][1] == 100 and pt[0][2] == -200 + 0x1000 // 4 and pt[0][3] == 300 and pt[15][3] > 300 + 16000 * 14 // 16 - 2 "
		"and pt[15][3] < 300 + 16000"), "the line runs from the ship to z + 16000");
	CHECK(DO("return T.M.tractor_points(T.self, { 100, -200, 300 }) == nil"), "no line under the beam grid");
	printf("test: the sparks\n");
	DO("T.M.init(T.self, {}) T.self.pend = 64 T.M.bursts(T.self, { 0, 1000, 0 }, 2) return 0");
	CHECK(DO("local n = 0 for k = 0, 127 do if T.self.part[k].alive then n = n + 1 end end return n == 64 and T.self.part[0].y > 1000"),
		"64 sparks spawn above the ship");
	CHECK(DO("for f = 1, 400 do T.M.bursts(T.self, { 0, 1000, 0 }, 2) end local n = 0 for k = 0, 127 do if T.self.part[k].alive then n = n + 1 end end return n") == 0,
		"they all fall back below the floor");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
