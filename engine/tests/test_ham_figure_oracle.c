/* test_ham_figure_oracle.c — HAM's stage figure against the real game, every clip (the score tiers 0, 1 and 2).
 *
 * Oracle: a pcsx-redux capture of a HAM round (BUST_HAM_FIGURE=<dir> holding battle_dump.lua's dump.bin / dump.txt with the
 * regions abs+801e41c4:4 (the figure's clock and clip), abs+800aee34:24@100*11 (the stage nodes' world matrices: 3 x 3 s16,
 * a pad, s32 x 3), abs+80077534:4, abs+8006876c:4 (the tier)). The engine's figure is run
 * through its three clips; at each real frame's clip and clock, node 0's world translation is compared with the engine's.
 * Skipped without the capture.
 */
#include <math.h>
#include <stdlib.h>

#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/script/content.h"
#include "../src/script/stage_script.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { MAXT = 4096 };
static f32 eng[3][MAXT][3];
static bool have[3][MAXT];

static int figure_index(void)
{
	bust_stage_def const *const sd = bust_content_stage(3);
	for (int k = 0; sd && k < sd->script_count; k++) {
		if (!strcmp(sd->scripts[k], "stages.figure")) {
			return k;
		}
	}
	return -1;
}

static bool node0(bust_scene const *const sc, f32 out[3])
{
	for (int k = 0; k < sc->pose_op_count; k++) {
		if (sc->pose_ops[k].kind == BUST_POSE_WORLD && sc->pose_ops[k].node == 0) {
			mat4 const *const m = &sc->pose_mats[sc->pose_ops[k].scale_div];
			out[0] = m->m[0][3]; out[1] = m->m[1][3]; out[2] = m->m[2][3];
			return true;
		}
	}
	return false;
}

static int cmp_f(void const *const a, void const *const b) { f32 const x = *(f32 const *)a, y = *(f32 const *)b; return (x > y) - (x < y); }

int main(int const argc, char **const argv)
{
	char const *const dir = getenv("BUST_HAM_FIGURE");
	if (argc < 2 || !argv[1][0] || !dir || !*dir) {
		printf("no disc tree or no BUST_HAM_FIGURE capture; skipped\nOK\n"); return 0;
	}
	char path[1024];
	snprintf(path, sizeof path, "%s/dump.bin", dir);
	FILE *const f = fopen(path, "rb");
	if (!f) {
		printf("no %s; skipped\nOK\n", path); return 0;
	}
	fseek(f, 0, SEEK_END);
	long const size = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8 *const cap = malloc((size_t)size);
	if (!cap || fread(cap, 1, (size_t)size, f) != (size_t)size) {
		fclose(f); printf("cannot read %s\n", path); return 1;
	}
	fclose(f);

	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 3, 1, 3);
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b), "the HAM round loads");
	int const fi = figure_index();
	CHECK(fi >= 0 && bust_stage_script_eval(fi, "self.on", 0), "the figure builds");
	if (failures) {
		printf("FAILED\n"); return 1;
	}
	/* the engine's pose at each (clip, clock): tier 0, then 1, then 2, each long enough for its clip to come round twice */
	for (int i = 0; i < 9000; i++) {
		int const tier = i < 3000 ? 0 : i < 6000 ? 1 : 2;
		int const clip = (int)bust_stage_script_eval(fi, "self.clip", -1), t = (int)bust_stage_script_eval(fi, "self.t", -1);
		b.clock.tick++;
		bust_stage_behaviours_tick(&st, &b, r, tier);
		f32 p[3];
		if (clip >= 0 && clip < 3 && t >= 0 && t < MAXT && node0(&sc, p)) {
			memcpy(eng[clip][t], p, sizeof p); have[clip][t] = true;
		}
	}
	/* the real frames: per clip, node 0's translation against the engine's at the same clock */
	long const fs = 16 + 4 + 36 * 11 + 4 + 4;
	for (int c = 0; c < 3; c++) {
		static f32 dy[4096], dx[4096], dz[4096];
		int n = 0, missing = 0;
		for (long i = 0; i + 1 <= size / fs; i++) {
			u8 const *const o = cap + i * fs + 16;
			/* the frame poses the figure from its clock, then advances it by the frame's 2 ticks: the RAM read at the vblank
			 * holds the clock after the advance, the matrices of the pose before it */
			int const clock = (o[0] | o[1] << 8) - 2, clip = o[2];
			u8 const *const n0 = o + 4;
			s32 const tx = (s32)rd32(n0 + 20), ty = (s32)rd32(n0 + 24), tz = (s32)rd32(n0 + 28);
			if (clip != c || (!tx && !ty && !tz)) {
				continue;
			}
			if (clock < 0 || clock >= MAXT || !have[c][clock]) {
				missing++; continue;
			}
			if (n < 4096) {
				dx[n] = eng[c][clock][0] - (f32)tx; dy[n] = eng[c][clock][1] - (f32)ty; dz[n] = eng[c][clock][2] - (f32)tz; n++;
			}
		}
		if (!n) {
			printf("  clip %d: no frames matched (%d without an engine sample)\n", c, missing); continue;
		}
		qsort(dx, (size_t)n, sizeof(f32), cmp_f); qsort(dy, (size_t)n, sizeof(f32), cmp_f); qsort(dz, (size_t)n, sizeof(f32), cmp_f);
		{
			int big = 0;
			for (int k = 0; k < n; k++) {
				big += fabsf(dy[k]) > 10.0f || fabsf(dx[k]) > 10.0f;
			}
			printf("  clip %d: %d of %d frames off by more than 10 units\n", c, big, n);
		}
		printf("  clip %d: %d frames (%d unmatched); engine - real, median (min..max): x %.1f (%.1f..%.1f)  y %.1f (%.1f..%.1f)  z %.1f (%.1f..%.1f)\n",
			c, n, missing, dx[n / 2], dx[0], dx[n - 1], dy[n / 2], dy[0], dy[n - 1], dz[n / 2], dz[0], dz[n - 1]);
		int far = 0;
		for (int k = 0; k < n; k++) {
			far += fabsf(dx[k]) > 6.0f || fabsf(dy[k]) > 6.0f || fabsf(dz[k]) > 6.0f;
		}
		CHECK(far * 100 <= n, "clip %d: node 0 within 6 units of the real game's in 99 %% of the frames (%d of %d past it)", c, far, n);
	}
	bust_setup_free(&st);
	bust_gfx_destroy(r);
	free(cap);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
