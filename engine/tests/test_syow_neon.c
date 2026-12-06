/* test_syow_neon.c — SYOW's neon (scripts/stages/beat_palettes.lua with SYOW's parameters) against the overlay's frame
 * function 0x801e20d0: before the first beat both rows flip every 20 ticks and the four pattern rows step every 10; from the
 * first beat on everything steps once a beat and the timers stop; free play goes back to the timers. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "SYOW", "stages.beat_palettes")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	/* the copies recorded as "src:row>dst:row" */
	DO("LOG = {} bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"bust.vram.clut_cyclers = function() end\n"
		"function HAS(x) for _, v in ipairs(LOG) do if v == x then return true end end return false end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the first frame applies every row\n");
	CHECK(DO("T.M.step(T.self, 2, false, false) return #LOG") == 2 + 4, "two toggles and four pattern rows");
	CHECK(DO("return HAS('10:8>0:10') and HAS('0:13>0:9')"), "toggle A to state 1 (TIM 10 row 8), toggle B to state 0 (TIM 0 row 13)");
	CHECK(DO("return HAS('10:4>1:2') and HAS('10:1>1:3') and HAS('10:2>1:4') and HAS('10:7>1:5')"), "pattern step 1 (0x06): rows 3 and 4 on");
	printf("test: the timers before the first beat\n");
	CHECK(DO("LOG = {} for i = 1, 4 do T.M.step(T.self, 2, false, false) end return #LOG") == 0, "nothing within 10 ticks");
	CHECK(DO("LOG = {} T.M.step(T.self, 2, false, false) return #LOG") == 1, "a pattern step after 10 ticks (0x06 to 0x0e: one row)");
	CHECK(DO("LOG = {} for i = 1, 5 do T.M.step(T.self, 2, false, false) end return #LOG") == 2 + 1, "both toggles after 20 ticks, with a pattern step (0x0e to 0x0f)");
	printf("test: once a beat from the first beat on\n");
	CHECK(DO("LOG = {} T.M.step(T.self, 2, true, false) return #LOG") >= 2, "the first beat flips both toggles");
	CHECK(DO("LOG = {} for i = 1, 40 do T.M.step(T.self, 2, false, false) end return #LOG") == 0, "no copy between beats");
	CHECK(DO("LOG = {} T.M.step(T.self, 2, true, false) return HAS('10:9>0:10') or HAS('10:8>0:10')"), "the next beat flips again");
	printf("test: free play goes back to the timers\n");
	CHECK(DO("LOG = {} for i = 1, 20 do T.M.step(T.self, 2, false, true) end return #LOG") > 4, "the timers run in free play");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
