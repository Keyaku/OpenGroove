/* test_stri_sign.c — STRI's sign (scripts/stages/clock_cells.lua with STRI's parameters, read from the overlay) against the
 * overlay's frame function 0x801e2654 and its copy f_801e182c: the 16 x 24 cell (game_ticks >> 7) % 3 of TIM 1 copied to
 * (8, 64) of its image, on the first frame (the setup leaves no cell) and then only when the cell changes. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "STRI", "stages.clock_cells")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	/* the copies recorded as "tim:sx,sy:w,h>dx,dy" */
	DO("LOG = {} bust.vram.move_image = function(t, sx, sy, w, h, dx, dy) LOG[#LOG + 1] = t .. ':' .. sx .. ',' .. sy .. ':' .. w .. ',' .. h .. '>' .. dx .. ',' .. dy end\n"
		"function CELL(c) local p = T.self.params return p.tim .. ':' .. p.cells[2 * c + 1] .. ',' .. p.cells[2 * c + 2] .. ':16,24>8,64' end\n"
		"function RUN(a, b) LOG = {} for t = a, b, 2 do T.M.frame(T.self, { tick = t }, 2) end return #LOG end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters the overlay holds\n");
	CHECK(DO("local p = T.self.params return p.tim == 1 and #p.cells == 6 and p.size[1] == 16 and p.size[2] == 24 and p.at[1] == 8 and p.at[2] == 64 and p.shift == 7 and p.count == 3"),
		"TIM 1, three cells, 16 x 24 to (8, 64), shift 7");
	printf("test: the cells by the clock\n");
	CHECK(DO("return RUN(0, 0) == 1 and LOG[1] == CELL(0)"), "the first frame copies cell 0");
	CHECK(DO("return RUN(2, 126)") == 0, "no copy within the first 128 ticks");
	CHECK(DO("return RUN(128, 128) == 1 and LOG[1] == CELL(1)"), "tick 128: cell 1");
	CHECK(DO("return RUN(130, 254)") == 0, "no copy until tick 256");
	CHECK(DO("return RUN(256, 256) == 1 and LOG[1] == CELL(2)"), "tick 256: cell 2");
	CHECK(DO("return RUN(384, 384) == 1 and LOG[1] == CELL(0)"), "tick 384: cell 0 again (a period of 192 game frames)");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
