/* test_kity_clut.c — KITY's palette (scripts/stages/clock_rows.lua with KITY's parameters, read from the overlay) against
 * the overlay's frame function 0x801e303c and its copy f_801e182c: with m = game_ticks % 1200, TIM 2's row 4 shows
 * rows[m // 300 + 1] while m % 300 < 271 and rows[0] otherwise, copied only when the step changes. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "KITY", "stages.clock_rows")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	/* the copies recorded as "tim:row>tim:row" */
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"function STEP(i) local p = T.self.params return p.tim .. ':' .. p.rows[i + 1] .. '>' .. p.tim .. ':' .. p.dst_row end\n"
		"function RUN(a, b) LOG = {} for t = a, b, 2 do T.M.frame(T.self, { tick = t }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters the overlay holds\n");
	CHECK(DO("local p = T.self.params return p.tim == 2 and #p.rows == 5 and p.dst_row == 4 and p.on == 271 and p.period == 1200 and p.phase == 300"),
		"TIM 2, five rows, row 4, 271 of 300 ticks");
	printf("test: the steps by the clock\n");
	CHECK(DO("return RUN(0, 0) == 1 and LOG[1] == STEP(1)"), "the first frame shows step 1");
	CHECK(DO("return RUN(2, 270)") == 0, "no copy through tick 270");
	CHECK(DO("return RUN(272, 272) == 1 and LOG[1] == STEP(0)"), "tick 272: the flash (step 0)");
	CHECK(DO("return RUN(274, 298)") == 0, "the flash holds to tick 298");
	CHECK(DO("return RUN(300, 300) == 1 and LOG[1] == STEP(2)"), "tick 300: step 2");
	CHECK(DO("return RUN(302, 900) == 4 and LOG[4] == STEP(4)"), "ticks 302..900: flash, step 3, flash, step 4");
	CHECK(DO("return RUN(902, 1200) == 2 and LOG[2] == STEP(1)"), "the flash, then tick 1200: step 1 again (a period of 600 game frames)");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
