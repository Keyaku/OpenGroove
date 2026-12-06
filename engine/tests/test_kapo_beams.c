/* test_kapo_beams.c — KAPO's light beams (scripts/stages/light_beams.lua with KAPO's parameters) against the overlay's
 * f_801e1994: off until the tier leaves 0 and on for good, the colour fading in dt a tick to the overlay's, the light's
 * circle, the beams' rows down to the floor, and the level by the angle to the light. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "KAPO", "stages.light_beams")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("bust.mesh.node_vertices = function() local t = {} for i = 0, 17 do t[i + 1] = { 1000 + 100 * i, -4000, 800 * (i % 3), 0 } end return t end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters\n");
	CHECK(DO("local c = T.self.params.colour return c[1] == 0xc0 and c[2] == 0xc0 and c[3] == 0xff"), "the colour (0xc0, 0xc0, 0xff)");
	CHECK(DO("return #T.self.beams") == 6, "six beams of three points");
	CHECK(DO("local p = T.self.beams[2][1] return p[1] == (1300 * 0x600) // 0x1000 and p[2] == -1500"), "the points scaled by 0x600 / 0x1000");
	printf("test: the gate and the fade\n");
	CHECK(DO("for i = 1, 50 do T.M.step(T.self, 0, 2) end return T.self.on and 1 or 0") == 0, "off at tier 0");
	CHECK(DO("T.M.step(T.self, 1, 2) T.M.step(T.self, 0, 2) return T.self.on and T.self.fade[1] == 4 and T.self.angle == 32"), "on from the first tier, for good; 2 a tick");
	CHECK(DO("T.M.step(T.self, 0, 0) return T.self.fade[1]") == 4, "paused: no fade");
	CHECK(DO("for i = 1, 200 do T.M.step(T.self, 0, 2) end local f = T.self.fade return f[1] == 0xc0 and f[2] == 0xc0 and f[3] == 0xff"), "faded in to the colour and held");
	printf("test: the light and the rows\n");
	CHECK(DO("T.self.angle = 0 local L = T.M.light(T.self) return L[1] == 8000 and L[2] == -6000 and L[3] == 0"), "the light at (8000, -6000, 0) at angle 0");
	CHECK(DO("local r = T.M.rows({ { 0, -3000, 0 }, { 100, -3000, 0 }, { 0, -3000, 100 } }, { 8000, -6000, 0 }) "
		"return r[5][1][1] == -4000 and r[5][1][2] == 0 and r[3][1][1] == -2000 and r[3][1][2] == -1500 and r[2][1][2] == -2250 and r[4][1][2] == -750"),
		"cast onto the floor away from the light; the half, quarter and three-quarter rows");
	CHECK(DO("return T.M.level({ -1000, 0, 0 }, { 8000, -6000, 0 })") == 0x1000, "straight away from the light: full");
	CHECK(DO("return T.M.level({ 1000, 0, 0 }, { 8000, -6000, 0 })") == 0, "towards the light: none");
	CHECK(DO("return T.M.level({ -1000, 0, 1000 }, { 8000, -6000, 0 })") == 0, "45 degrees off: none");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
