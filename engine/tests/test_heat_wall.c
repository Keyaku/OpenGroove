/* test_heat_wall.c — HEAT's video wall from the disc (scripts/stages/video_wall.lua with HEAT's parameters): node 4 gives
 * 2 x 8 panels in an octagonal ring, the animation frame follows the ticks, a tier change queues tiles that light and throw
 * sparks. */
#include <math.h>
#include <stdarg.h>

#include "../src/model/stage.h"
#include "stage_script_util.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static s64 lua(char const *fmt, ...) __attribute__((format(printf, 1, 2)));
static s64 lua(char const *const fmt, ...)
{
	char src[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(src, sizeof src, fmt, ap);
	va_end(ap);
	return stage_script_do(src, -999999);
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	if (!stage_script_load(argv[1], "HEAT", "stages.video_wall")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_archive *const ar = a ? bust_assets_archive(a, "STAGEE/ST_HEAT.DFS") : NULL;
	if (!ar) {
		printf("no STAGEE/ST_HEAT.DFS; skipped\nOK\n"); return 0;
	}
	static bust_stage st;
	CHECK(bust_stage_load(&st, ar), "HEAT loads");
	static char src[16384];
	int n = snprintf(src, sizeof src, "V = {");
	u8 const *const nd = st.mesh.data + st.mesh.nodes[4].state_off;
	for (u32 i = 0; i < rd32(nd + 8); i++) {
		u8 const *const v = nd + 0x0c + 8 * i;
		n += snprintf(src + n, sizeof src - (size_t)n, "{%d,%d,%d},", (s16)rd16(v), (s16)rd16(v + 2), (s16)rd16(v + 4));
	}
	snprintf(src + n, sizeof src - (size_t)n, "} T.M.build(T.self, V) return T.self.on");
	CHECK(stage_script_do(src, 0), "the wall builds from node 4");

	printf("test: the ring\n");
	for (int k = 0; k < 8; k++) {
		s64 const x = lua("return T.self.vert[0][%d][0][1]", k), y = lua("return T.self.vert[0][%d][0][2]", k), z = lua("return T.self.vert[0][%d][0][3]", k);
		double const rad = sqrt((double)(x * x + z * z));
		CHECK(rad > 3000 && rad < 5000 && y > 7000, "upper panel %d corner (%lld %lld %lld)", k, (long long)x, (long long)y, (long long)z);
		/* the 5 x 5 fill: the centre is the mean of the four corners within rounding */
		CHECK(lua("local g = T.self.vert[0][%d] return math.abs(g[12][2] - (g[0][2] + g[4][2] + g[20][2] + g[24][2]) / 4) < 4", k),
			"panel %d centre", k);
	}

	printf("test: the animation and the lit tiles\n");
	lua("T.M.frame(T.self, { tier = 0, tick = 10 }, 2) return 0");
	CHECK(lua("local p, tim, row, u, v = T.M.tile(T.self, 0, 0, 1) return tim == 2 and u[1] == 64 + 32 and u[2] == 64 + 63 and v[1] == 0 and v[3] == 47"),
		"frame 5 tile 1");
	CHECK(lua("local p, tim, row, u, v = T.M.tile(T.self, 1, 0, 4) return v[1] == 128 + 48 and v[3] == 128 + 63"), "wall 1 row 1");
	CHECK(lua("return not T.self.lit_any and T.self.pending == 0"), "nothing lit at tier 0");
	lua("T.M.frame(T.self, { tier = 1, tick = 12 }, 2) return 0");
	CHECK(lua("return T.self.pending") >= 0x1f, "tier 1 queues 0x20 (%lld)", (long long)lua("return T.self.pending"));
	lua("for f = 0, 399 do T.M.frame(T.self, { tier = 1, tick = 14 + 2 * f }, 2) end return 0");
	s64 const lit = lua("local n = 0 for w = 0, 1 do for p = 0, 7 do for t = 0, 15 do if T.self.lit[w][p][t] then n = n + 1 end end end end return n");
	CHECK(lua("return T.self.lit_any") && lit == 0x20 && lua("return T.self.pending") == 0, "0x20 tiles lit (%lld)", (long long)lit);
	CHECK(lua("for w = 0, 1 do for p = 0, 7 do for t = 0, 15 do if T.self.lit[w][p][t] then local _, tim, row, u, v = T.M.tile(T.self, w, p, t) "
		"return tim == 5 and row == 4 and math.min(v[1], v[3]) >= 0xc0 end end end end return false"), "a lit tile uses TIM 5");

	printf("test: the drawn list\n");
	/* the flat list the tiles' set is made from and updated with is every tile's M.tile, when it is first made and when only
	 * its art is written again (another frame of the animation, with tiles lit) */
	static char const *const same = "T.M.build_tiles(T.self) local o = T.self.tiles for w = 0, 1 do for p = 0, 7 do for t = 0, 15 do "
		"local c, tim, row, u, v = T.M.tile(T.self, w, p, t) local n = ((w * 8 + p) * 16 + t) * 18 "
		"for j = 1, 4 do for a = 1, 3 do if o[n + (j - 1) * 3 + a] ~= c[j][a] then return false end end end "
		"if o[n + 13] ~= u[1] or o[n + 14] ~= u[2] or o[n + 15] ~= v[1] or o[n + 16] ~= v[3] or o[n + 17] ~= tim or o[n + 18] ~= row then return false end "
		"end end end return #o == 4608";
	CHECK(lua("%s", same), "the list is the tiles', first made");
	for (int f = 0; f < 5; f++) {
		lua("T.M.frame(T.self, { tier = 1, tick = %d }, 2) return 0", 900 + 2 * f);
		CHECK(lua("%s", same), "the list is the tiles', frame %d", f);
	}

	printf("test: the round's start\n");
	/* the script's own init over stand-ins for the engine's sets: every tile goes into both, and the list they are made from
	 * (128 KiB) is not kept through the round */
	CHECK(lua("local mesh, scene, n = bust.mesh, bust.scene, 0 "
		"bust.mesh = { node_vertices = function() return V end } "
		"bust.scene = { quads = function() return {} end, billboards = function() return {} end, quad = function() n = n + 1 end, quad_off = function() end } "
		"local self = { params = T.self.params } T.M.init(self, {}) bust.mesh, bust.scene = mesh, scene "
		"return self.on and n == 512 and self.tiles == nil and self.unlit_set ~= nil and self.lit_set ~= nil"), "the tiles are in the sets, their list gone");

	printf("test: the sparks\n");
	lua("T.M.build(T.self, V) T.M.frame(T.self, { tier = 1, tick = 2 }, 2) return 0");
	s64 const peak = lua("local peak = 0 for f = 0, 599 do T.M.frame(T.self, { tier = 1, tick = 4 + 2 * f }, 2) local n = 0 "
		"for k = 0, 95 do if T.self.spark[k].alive then n = n + 1 end end if n > peak then peak = n end end return peak");
	CHECK(peak >= 8, "lit tiles spawn sparks (peak %lld)", (long long)peak);
	CHECK(lua("local n = 0 for k = 0, 95 do if T.self.spark[k].alive then n = n + 1 end end return n") < 96, "sparks die out");
	bust_stage_free(&st);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
