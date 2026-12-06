/* test_robo_walls.c — ROBO's walls and corner panels (scripts/stages/arena_walls.lua with ROBO's parameters) against the
 * overlay's f_801e1f5c and f_801e2510: the parameters read from the overlay, the 56 wall tiles' places, the four panels'
 * corners, and the panels' palette rows stepping once a beat through the table, two of them half a turn on. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "ROBO", "stages.arena_walls")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("bust.vram.composed_texture = function() return 1 end T.M.init(T.self, {}) return 0");
	printf("test: the parameters\n");
	CHECK(DO("return T.self.params.wall_row") == 14 && DO("return T.self.params.panel_row") == 12, "the walls' row 14, the panels' rows from 12");
	CHECK(DO("local t = T.self.params.table return #t == 8 and t[1] <= 2 and t[8] <= 2"), "the panels' table: 8 rows 0..2");
	printf("test: the walls\n");
	CHECK(DO("return #T.self.wall") == 56, "eight rows of seven tiles");
	CHECK(DO("local w = T.self.wall return w[1][1][3] == 0x580 and w[7][1][3] == 0x580 + 6 * 0x1e4 and w[1][1][1] == 0x240 and w[1][2][1] == 0x300 "
		"and w[1][1][2] == 0x130 and w[1][3][2] == 0"), "the first row: z 0x580 outwards by 0x1e4, x 0x240..0x300, 0x130 tall");
	CHECK(DO("local w = T.self.wall[57 - 7] return w[1][1] == -0x580 and w[1][3] == 0x240 and T.self.wall[56][1][1] == -0x580 - 6 * 0x1e4"),
		"the last row: x -0x580 outwards, z 0x240..0x300");
	printf("test: the panels\n");
	CHECK(DO("local c = T.M.panel({ -0x300, -0x340, 0xc0, 0, false }) return c[2][1] == -0x240 and c[2][2] == 0x160 and c[4][2] == 0"),
		"a panel 0xc0 wide, 0x160 tall from the floor");
	CHECK(DO("local t = T.self.params.table T.self.step = 0 local a, b = T.M.panel_row(T.self, false), T.M.panel_row(T.self, true) "
		"return a == 12 + t[1] and b == 12 + t[5]"), "two panels at step 0, two at step 4");
	CHECK(DO("for i = 1, 9 do T.M.beat(T.self) end return T.self.step") == 1, "one step a beat, mod 8");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
