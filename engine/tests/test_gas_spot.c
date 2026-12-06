/* test_gas_spot.c — GAS's spinning spotlights (scripts/stages/spinning_spots.lua with GAS's parameters, ST_GAS 0x801e2428):
 * the speed ramp, the angle and the pool test on a synthetic square pool. */
#include <string.h>

#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "GAS", "stages.spinning_spots")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	printf("test: speed and angle\n");
	stage_script_do("T.self.speed, T.self.angle, T.self.on = 0, 0, true for f = 1, 300 do T.M.frame(T.self, { tier = 0 }, 2) end return 0", 0);
	CHECK(stage_script_do("return T.self.speed == 0 and T.self.angle == 0", 0), "tier 0 idles");
	CHECK(stage_script_do("for f = 1, 300 do T.M.frame(T.self, { tier = 1 }, 2) end return T.self.speed", -1) == 0x80, "tier 1 tops out at 0x80");
	s64 const a0 = stage_script_do("return T.self.angle", -1);
	CHECK(stage_script_do("for f = 1, 600 do T.M.frame(T.self, { tier = 2 }, 2) end return T.self.speed", -1) == 0x200, "tier 2 tops out at 0x200");
	CHECK(stage_script_do("return T.self.angle", -1) != a0, "the angle turns");
	/* the turn goes to the four beams and to root slot 0, where 0x801e24cc..0x801e2508 builds it (node 0 on GAS) */
	/* (the harness loads no stage mesh: root_node stands in for GAS's, whose root slots are its nodes in order) */
	CHECK(stage_script_do("local seen, turn, root = {}, bust.mesh.turn_y, bust.mesh.root_node "
		"bust.mesh.turn_y = function(n, a) seen[#seen + 1] = n .. ':' .. a end "
		"bust.mesh.root_node = function(k) return k end "
		"T.M.frame(T.self, { tier = 2 }, 2) bust.mesh.turn_y, bust.mesh.root_node = turn, root "
		"local want = {} for _, n in ipairs(T.self.params.nodes) do want[#want + 1] = n .. ':' .. T.self.angle end "
		"want[#want + 1] = '0:' .. T.self.angle "
		"return table.concat(seen, ' ') == table.concat(want, ' ') and T.self.params.root_slot == 0", 0),
		"the four beams and root slot 0's node take the turn");
	printf("test: the pools\n");
	/* pool 0: the square x, z in [800, 1600] (raw; the test scales by 3/8) at y 52; the others far away */
	stage_script_do("local p = { { 2133, 52, 2133 }, { 4266, 52, 2133 }, { 4266, 52, 4266 }, { 2133, 52, 4266 } }\n"
		"for k = 1, 3 do for i = 0, 3 do p[#p + 1] = { 20000, 52, 20000 + 100 * i * (i & 1) } end end\n"
		"T.self.pools, T.self.angle = p, 0 return 0", 0);
	CHECK(stage_script_do("return T.M.lit(T.self, { 1200, 0, 1200 })", 0), "a dancer in the pool is lit");
	CHECK(!stage_script_do("return T.M.lit(T.self, { 0, 0, 0 })", 1), "a dancer at the origin is not");
	stage_script_do("T.self.angle = 0x400 return 0", 0);   /* a quarter turn: (x, z) -> (z, -x) */
	CHECK(!stage_script_do("return T.M.lit(T.self, { 1200, 0, 1200 })", 1), "the pool has turned away");
	CHECK(stage_script_do("return T.M.lit(T.self, { 1200, 0, -1200 })", 0), "the pool is where the rotation puts it");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
