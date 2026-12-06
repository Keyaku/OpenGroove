/* test_gas_steam.c — GAS's steam (scripts/stages/steam_puffs.lua with GAS's parameters) against the overlay's 0x801e2340:
 * the vectors read from the overlay, the vent directions the setup makes, a jet's 12 puffs revealed a frame apart and
 * spent together, the jet's point stepping 16..19, and the two vents started and spent together. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "GAS", "stages.steam_puffs")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	/* 34 points of the data node, point i at (100 i, 0, 0); a rand() stream fixed by the test */
	DO("bust.mesh.node_vertices = function() local t = {} for i = 0, 33 do t[i + 1] = { 100 * i, 0, 0, 0 } end return t end\n"
		"bust.vram.texture = function() return 1 end\n"
		"function FRAMES(n) for i = 1, n do T.M.frame(T.self, { tick = 2 * i }, 2) end end\n"
		"T.M.init(T.self, {}) T.self.rng = bust.math.rng(7) return 0");
	printf("test: the parameters from the overlay\n");
	CHECK(DO("local d = T.self.params.jet_dir return d[1] == 0 and d[2] == -4096 and d[3] == 0"), "the jet's vector (0, -4096, 0)");
	CHECK(DO("local b = T.self.params.bases return #b == 3 and b[1][3] == 4096 and b[2][2] == 4096 and b[3][2] == -4096"), "the vents' three vectors");
	CHECK(DO("return T.self.params.row") == 11 && DO("return T.self.params.node") == 16, "palette row 11, data node 16");
	CHECK(DO("local d = T.self.dirs[23] return d[1] == 0 and d[2] == 0 and d[3] == 4096"), "point 23: the first vector unturned (k 0)");
	CHECK(DO("local d = T.self.dirs[26] return d[1] == 0 and d[2] == 0 and d[3] == -4096"), "point 26: the first vector a half turn round (k 8)");
	printf("test: a jet\n");
	CHECK(DO("local n = 0 while not T.self.jet_on and n < 5000 do FRAMES(1) n = n + 1 end return T.self.jet_on and T.self.jet_point") == 16,
		"a jet starts within a while, at point 16");
	CHECK(DO("local p = T.self.jet[12].pos return p[1] == 1600 * 0x600 // 0x1000 and p[2] == -0x96 and p[3] == 0x28"), "its puffs at the point x 3 / 8, y - 0x96, z + 0x28");
	CHECK(DO("FRAMES(11) return T.self.jet_count") == 12, "one puff more a frame, up to 12");
	CHECK(DO("local n = 0 while not T.self.jet_done and n < 200 do FRAMES(1) n = n + 1 end return n") < 40, "spent within 40 frames (0x80, 4 a frame)");
	CHECK(DO("return T.self.jet_point") == 17, "the next jet from point 17");
	CHECK(DO("T.self.jet_point = 19 T.self.jet_on, T.self.jet_done = true, false T.self.jet_first = 12 FRAMES(1) return T.self.jet_point") == 16,
		"after point 19, 16 again");
	printf("test: the vents\n");
	CHECK(DO("local n = 0 while not T.self.vents_on and n < 5000 do FRAMES(1) n = n + 1 end return T.self.vents_on"), "the vents start within a while");
	CHECK(DO("local a, b = T.self.vent[1].point, T.self.vent[2].point "
		"if T.self.jet_point < 18 then return a >= 24 and a <= 26 and b >= 30 and b <= 33 end return a >= 20 and a <= 23 and b >= 27 and b <= 29"),
		"their points by the jet's");
	CHECK(DO("local n = 0 while T.self.vents_on and n < 200 do FRAMES(1) n = n + 1 if T.self.vents_done == 1 then return -1 end end return n") > 0,
		"both vents spent on the same frame");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
