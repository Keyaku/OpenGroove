/* test_syow_show.c — SYOW's beat-driven sparks (scripts/stages/beat_sparks.lua with SYOW's parameters): nothing at tier 0,
 * bursts on the beat at tier 1, confetti every second bar at tier 2, sparks bounce and die, the swing relaxes, the puppet
 * jumps at tier 2 and sways in free play. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "SYOW", "stages.beat_sparks")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("function ALIVE() local n = 0 for k = 0, 95 do if T.self.spark[k].alive then n = n + 1 end end return n end\n"
		"function RUN(n, tier, every, free) for i = 0, n - 1 do T.M.step(T.self, tier, 2, every > 0 and i % every == 0, free) end end\n"
		"T.M.show_init(T.self) T.M.puppet_init(T.self, { 3254, 539, -3168 }) return 0");
	printf("test: tier 0 is quiet\n");
	DO("RUN(60, 0, 8, false) return 0");
	CHECK(DO("return ALIVE()") == 0, "no sparks at tier 0");
	printf("test: the beat throws sparks\n");
	CHECK(DO("RUN(8, 1, 4, false) return ALIVE() > 0 and T.self.swing < 0"), "tier 1 beats throw sparks and kick the swing");
	CHECK(DO("RUN(100, 1, 0, false) return T.self.swing") == 0, "the swing relaxes");
	printf("test: confetti at tier 2\n");
	CHECK(DO("local peak = 0 for i = 0, 199 do T.M.step(T.self, 2, 2, i % 4 == 0, false) peak = math.max(peak, ALIVE()) end return peak") >= 20,
		"confetti fills the pool");
	CHECK(DO("for k = 0, 95 do local p = T.self.spark[k] if p.alive then local t = T.self.params.sprites[p.idx % 6 + 1] return t[1] >= 5 and t[1] <= 9 and t[4] > 0 and t[5] > 0 end end return true"),
		"the sprites' TIMs and sizes");
	CHECK(DO("RUN(400, 0, 0, false) return ALIVE()") == 0, "sparks die out");
	printf("test: the puppet\n");
	CHECK(DO("T.M.show_init(T.self) T.M.puppet_init(T.self, { 3254, 539, -3168 }) local jump = false "
		"for i = 0, 599 do T.M.step(T.self, 2, 2, i % 6 == 0, false) if T.self.pstate == 1 then jump = true end end return jump and T.self.pstate >= 2"),
		"the tier-2 beats send the puppet on its jump");
	CHECK(DO("RUN(20, 2, 0, true) return T.self.pstate") >= 4, "free play ends the choreography");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
