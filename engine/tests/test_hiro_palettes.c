/* test_hiro_palettes.c — HIRO's palette rows (scripts/stages/clock_rows.lua and clock_band.lua with HIRO's parameters, read
 * from the overlay) against the overlay's frame function 0x801e3bcc: TIM 0's row 5 steps through a 900-tick period of
 * three 300-tick phases with a flash from tick 271 of each; TIM 1's rows 14 and 15 show TIM 3's rows k and k + 1 of the
 * band table, k = (game_ticks >> 5) % 6; each copied only when its step changes. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HIRO", "stages.clock_rows")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"function STEP(i) local p = T.self.params return p.tim .. ':' .. p.rows[i + 1] .. '>' .. p.tim .. ':' .. p.dst_row end\n"
		"function RUN(a, b) LOG = {} for t = a, b, 2 do T.M.frame(T.self, { tick = t }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the flash row\n");
	CHECK(DO("local p = T.self.params return p.tim == 0 and #p.rows == 4 and p.dst_row == 5 and p.on == 271 and p.period == 900 and p.phase == 300"),
		"TIM 0's row 5, four rows, 271 of 300 ticks of 900");
	CHECK(DO("return RUN(0, 0) == 1 and LOG[1] == STEP(1)"), "the first frame shows step 1");
	CHECK(DO("return RUN(2, 270)") == 0, "no copy through tick 270");
	CHECK(DO("return RUN(272, 300) == 2 and LOG[1] == STEP(0) and LOG[2] == STEP(2)"), "the flash at 272, step 2 at 300");
	CHECK(DO("return RUN(302, 900) == 4 and LOG[4] == STEP(1)"), "flash, step 3, flash, and step 1 again at 900");
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HIRO", "stages.clock_band")) {
		printf("FAIL: no band\n"); return 1;
	}
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"function ROW(k, j) local p = T.self.params return p.src_tim .. ':' .. p.rows[k + j + 1] .. '>' .. p.dst_tim .. ':' .. (p.dst_row + j) end\n"
		"function RUN(a, b) LOG = {} for t = a, b, 2 do T.M.frame(T.self, { tick = t }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the band rows\n");
	CHECK(DO("local p = T.self.params return p.src_tim == 3 and p.dst_tim == 1 and #p.rows == 7 and p.dst_row == 14 and p.n == 2 and p.shift == 5 and p.count == 6"),
		"TIM 3's rows over TIM 1's 14 and 15, seven entries, shift 5, six steps");
	CHECK(DO("return RUN(0, 0) == 2 and LOG[1] == ROW(0, 0) and LOG[2] == ROW(0, 1)"), "the first frame copies both rows");
	CHECK(DO("return RUN(2, 30)") == 0, "no copy within 32 ticks");
	CHECK(DO("return RUN(32, 32) == 2 and LOG[1] == ROW(1, 0) and LOG[2] == ROW(1, 1)"), "tick 32: step 1, both rows");
	CHECK(DO("return RUN(34, 192) == 10 and LOG[9] == ROW(0, 0) and LOG[10] == ROW(0, 1)"), "steps 2..5, then step 0 again at tick 192");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
