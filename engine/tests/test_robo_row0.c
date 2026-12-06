/* test_robo_row0.c — ROBO's row 0 (scripts/stages/clock_bits.lua with ROBO's parameters, read from the overlay) against
 * the overlay's frame function 0x801e4cfc and its copy f_801e1860: with a = game_ticks >> 4, TIM 1's row 0 shows
 * rows[a & 1], or rows[(a & 1) | 2] while a & 0x20 is set, copied only when the step changes. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "ROBO", "stages.clock_bits")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"function STEP(i) local p = T.self.params return p.tim .. ':' .. p.rows[i + 1] .. '>' .. p.tim .. ':' .. p.dst_row end\n"
		"function RUN(a, b) LOG = {} for t = a, b, 2 do T.M.frame(T.self, { tick = t }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters the overlay holds\n");
	CHECK(DO("local p = T.self.params return p.tim == 1 and #p.rows == 4 and p.dst_row == 0 and p.shift == 4 and p.high == 0x20"),
		"TIM 1's row 0, four rows, game_ticks >> 4, the second bit 0x20");
	printf("test: the steps by the clock\n");
	CHECK(DO("return RUN(0, 0) == 1 and LOG[1] == STEP(0)"), "the first frame shows step 0");
	CHECK(DO("return RUN(2, 14)") == 0, "no copy within 16 ticks");
	CHECK(DO("return RUN(16, 16) == 1 and LOG[1] == STEP(1)"), "tick 16: step 1");
	CHECK(DO("return RUN(18, 510) == 30 and LOG[30] == STEP(1)"), "steps 0 and 1 alternate every 16 ticks to tick 511");
	CHECK(DO("return RUN(512, 512) == 1 and LOG[1] == STEP(2)"), "tick 512: step 2 (the second bit)");
	CHECK(DO("return RUN(514, 1022) == 31 and LOG[31] == STEP(3)"), "steps 2 and 3 alternate to tick 1023");
	CHECK(DO("return RUN(1024, 1024) == 1 and LOG[1] == STEP(0)"), "tick 1024: step 0 again");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
