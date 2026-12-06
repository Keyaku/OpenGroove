/* test_kapo_palette.c — KAPO's palette row (scripts/stages/swing_panels.lua with KAPO's parameters, read from the overlay)
 * against the overlay's frame function 0x801e2f34 and its copy f_801e2cc4: after the doors' swing, TIM 1's row 1 shows
 * the shut row while the angle is 0 and the open row from the frame the doors start opening (the change to tier 2), each
 * copied only when it changes. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "KAPO", "stages.swing_panels")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"bust.sound.play = function() end bust.mesh.hinge = function() end\n"
		"function ROW(s) local p = T.self.params return p.palette[1] .. ':' .. p.palette_rows[s + 1] .. '>' .. p.palette[1] .. ':' .. p.palette[2] end\n"
		"function RUN(n, tier) LOG = {} for i = 1, n do T.M.frame(T.self, { tier = tier }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters the overlay holds\n");
	CHECK(DO("local p = T.self.params return p.palette[1] == 1 and p.palette[2] == 1 and #p.palette_rows == 2 and p.tier == 2"),
		"TIM 1's row 1, two source rows, the doors at tier 2");
	printf("test: the row by the doors\n");
	CHECK(DO("return RUN(1, 0) == 1 and LOG[1] == ROW(1)"), "the first frame shows the shut row");
	CHECK(DO("return RUN(600, 1)") == 0, "no copy while the doors stay shut (tier 1)");
	CHECK(DO("return RUN(1, 2) == 1 and LOG[1] == ROW(0) and T.self.angle > 0"), "the frame of the change to tier 2 shows the open row");
	CHECK(DO("return RUN(200, 2) + RUN(200, 1) + RUN(200, 2)") == 0, "no copy after: the doors stay open through tier changes");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
