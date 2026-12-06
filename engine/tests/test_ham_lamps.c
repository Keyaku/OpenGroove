/* test_ham_lamps.c — HAM's lamps (scripts/stages/clock_lamps.lua with HAM's parameters, read from the overlay) against the
 * overlay's frame function 0x801e21dc and its copy f_801e2058: row i of four is lit while (game_ticks & 0xff) >> 6 == i
 * (TIM 6's row i over TIM 0's row 7 + i), dim otherwise (TIM 0's row 11 + i), each copied when its state changes; the
 * setup leaves every row dim. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HAM", "stages.clock_lamps")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"function LIT(i) local p = T.self.params return p.lit_tim .. ':' .. i .. '>' .. p.tim .. ':' .. (p.dst_first + i) end\n"
		"function DIM(i) local p = T.self.params return p.tim .. ':' .. (p.dim_first + i) .. '>' .. p.tim .. ':' .. (p.dst_first + i) end\n"
		"function RUN(a, b) LOG = {} for t = a, b, 2 do T.M.frame(T.self, { tick = t }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters the overlay holds\n");
	CHECK(DO("local p = T.self.params return p.tim == 0 and p.lit_tim == 6 and p.dim_first == 11 and p.dst_first == 7 and p.n == 4 and p.shift == 6"),
		"TIM 0's rows 7..10, lit from TIM 6, dim from rows 11..14, 64 ticks a row");
	printf("test: the lamps by the clock\n");
	CHECK(DO("return RUN(0, 0) == 1 and LOG[1] == LIT(0)"), "the first frame lights row 0 only (the others are dim already)");
	CHECK(DO("return RUN(2, 62)") == 0, "no copy within 64 ticks");
	CHECK(DO("return RUN(64, 64) == 2 and LOG[1] == DIM(0) and LOG[2] == LIT(1)"), "tick 64: row 0 dims, row 1 lights");
	CHECK(DO("return RUN(66, 254) == 4 and LOG[4] == LIT(3)"), "rows 2 and 3 in turn");
	CHECK(DO("return RUN(256, 256) == 2 and LOG[1] == LIT(0) and LOG[2] == DIM(3)"), "tick 256: row 0 again");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
