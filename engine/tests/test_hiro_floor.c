/* test_hiro_floor.c — HIRO's disco floor (scripts/stages/pattern_floor.lua with HIRO's parameters; ST_HIRO f_801e1f04): the
 * checkerboard it starts with, the rings after a tier-1 change, the spiral after tier 2, and the light the tile under a
 * dancer gives (0x801e467c). */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static int map(int i) { char s[80]; snprintf(s, sizeof s, "return T.self.map[%d]", i + 1); return (int)stage_script_do(s, -1); }
static int mode(void) { return (int)stage_script_do("return T.self.mode", -1); }
static void frame(int const tier) { char s[120]; snprintf(s, sizeof s, "T.M.frame(T.self, { tier = %d }, 2) return 0", tier); stage_script_do(s, 0); }
static void init(void) { stage_script_do("T.M.init(T.self, {}) T.self.on = true return 0", 0); }

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HIRO", "stages.pattern_floor")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	init();
	printf("test: the checkerboard\n");
	CHECK(mode() == 1 && map(0) == 11 && map(1) == 9 && map(12) == 9 && map(13) == 11, "checker %d %d %d %d", map(0), map(1), map(12), map(13));
	for (int i = 0; i < 0x21; i++) {
		frame(0);   /* built at t 0x40: the phase flips */
	}
	CHECK(map(0) == 9 && map(1) == 11, "flipped %d %d", map(0), map(1));
	printf("test: the rings at tier 1\n");
	frame(1);
	CHECK(mode() == 2, "mode %d", mode());
	int ok = 1;
	for (int k = 0; k < 12; k++) {
		ok &= map(k) == 9 && map(k * 12) == 9 && map(11 * 12 + k) == 9 && map(k * 12 + 11) == 9;
	}
	CHECK(ok && map(13) == 10 && map(5 * 12 + 5) == 9, "rings: outer %d, ring 1 %d, centre %d", map(0), map(13), map(5 * 12 + 5));
	printf("test: the spiral at tier 2\n");
	for (int i = 0; i < 40; i++) {
		frame(2);
	}
	CHECK(mode() == 3, "mode %d", mode());
	int lit = 0;
	for (int k = 0; k < 144; k++) {
		lit += map(k) >= 9;
	}
	CHECK(lit > 50, "the spiral has painted %d tiles", lit);
	printf("test: the light under a dancer\n");
	init();
	s64 const rgb = stage_script_do("local c = T.M.light(T.self, 0, 0) return c[1] * 65536 + c[2] * 256 + c[3]", -1);   /* tile (6, 6): row 11 at t 0, red */
	CHECK(rgb == 31 * 65536, "light %06llx", (long long)rgb);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
