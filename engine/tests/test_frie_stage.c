/* test_frie_stage.c — FRIE's stage show (scripts/stages/wind_show.lua with FRIE's parameters, the props' rest from the disc):
 * the wind starts at tier 1, the progress reaches 0x1800 at tier 2, the props shake, fly away in turn, the trigger prop sets
 * the light set's word, and the three rocking nodes sway. */
#include "../src/model/stage.h"
#include "stage_script_util.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_archive *const ar = a ? bust_assets_archive(a, "STAGEE/ST_FRIE.DFS") : NULL;
	if (!ar) {
		printf("no STAGEE/ST_FRIE.DFS; skipped\nOK\n");
		if (a) {
			bust_assets_close(a);
		}
		return 0;
	}
	if (!stage_script_load(argv[1], "FRIE", "stages.wind_show")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_stage st;
	CHECK(bust_stage_load(&st, ar), "FRIE loads");
	CHECK(st.mesh.node_count >= 25, "the stage has the props and the rocking nodes (%d nodes)", st.mesh.node_count);
	char src[2000];
	int o = snprintf(src, sizeof src, "local rest = {} ");
	static int const props[20] = { 0, 19, 1, 18, 2, 17, 3, 16, 4, 15, 5, 14, 6, 13, 7, 12, 8, 11, 9, 10 };
	for (int i = 0; i < 20; i++) {
		mat4 const *const w = &st.mesh.nodes[props[i]].world;
		o += snprintf(src + o, sizeof src - (size_t)o, "rest[%d] = { %d, %d, %d } ", i + 1, (s32)w->m[0][3], (s32)w->m[1][3], (s32)w->m[2][3]);
	}
	snprintf(src + o, sizeof src - (size_t)o, "T.M.setup(T.self, rest) FAR = { { 100000, 100000 }, { -100000, 100000 } } "
		"function RUN(n, tier) for _ = 1, n do T.M.step(T.self, tier, 2, FAR) end end "
		"function WIND(type) local n = 0 for k = 0, 63 do local d = T.self.debris[k] if d.alive and (not type or d.type == type) then n = n + 1 end end return n end return 0");
	DO(src);

	printf("test: tier 0 is quiet\n");
	CHECK(DO("RUN(50, 0) local s = T.self return WIND() == 0 and s.mode == 0 and s.progress == 0"), "no wind, no progress at tier 0");

	printf("test: tier 1 blows streaks\n");
	CHECK(DO("local peak = 0 for _ = 1, 100 do RUN(1, 1) peak = math.max(peak, WIND(0)) end return peak") > 10, "streaks fly");
	CHECK(DO("return T.self.mode") == 0, "no progress at tier 1");

	printf("test: tier 2 breaks the stage up\n");
	CHECK(DO("local o = T.self.orbit[0] return o.active and (o.out[1] ~= 0x80 or o.out[2] ~= 0 or o.out[3] ~= -0x80)"), "node 20 rocks");
	DO("RUN(1200, 2) return 0");
	CHECK(DO("return T.self.mode == 2 and T.self.progress == 0x1800"), "the progress tops out");
	CHECK(DO("local n = 0 for i = 0, 19 do if T.self.prop[i].state >= 2 then n = n + 1 end end return n") == 20, "every prop has taken off");
	CHECK(DO("local n = 0 for i = 0, 19 do if not T.self.prop[i].alive then n = n + 1 end end return n > 0 and T.self.light3"),
		"props leave and the trigger prop sets the light set's word");
	CHECK(DO("return not T.self.prop[0].alive"), "node 0 is gone (hidden) once it has flown off");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
