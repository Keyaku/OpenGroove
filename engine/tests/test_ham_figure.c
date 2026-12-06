/* test_ham_figure.c — HAM's clip-animated stage figure (scripts/stages/figure.lua with HAM's parameters): in a loaded HAM
 * round, the pose follows the clip (node 0 moves along the counter), and at the clip's end the clip of the current score
 * tier takes over. */
#include <math.h>

#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/script/content.h"
#include "../src/script/stage_script.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The script's index among HAM's stage scripts. */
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

/* Node 0's world x as the script posed it this frame (its WORLD pose), or NAN. */
static f32 node0_x(bust_scene const *const sc)
{
	for (int k = 0; k < sc->pose_op_count; k++) {
		if (sc->pose_ops[k].kind == BUST_POSE_WORLD && sc->pose_ops[k].node == 0) {
			return sc->pose_mats[sc->pose_ops[k].scale_div].m[0][3];
		}
	}
	return NAN;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 3, 1, 3);   /* HAM on HAM's stage */
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b), "the HAM round loads");
	int const fi = figure_index();
	CHECK(fi >= 0 && bust_stage_script_eval(fi, "self.on", 0), "the figure builds from the archive's last entry");
	printf("test: the pose follows the clip\n");
	f32 const x0 = node0_x(&sc);
	for (int i = 0; i < 80; i++) {
		b.clock.tick++; bust_stage_behaviours_tick(&st, &b, r, 0);
	}
	f32 const x1 = node0_x(&sc);
	CHECK(!isnan(x0) && fabsf(x1 - x0) > 100.0f, "the figure moves along the counter (%.0f -> %.0f)", x0, x1);
	printf("test: the tier's clip takes over\n");
	CHECK(bust_stage_script_eval(fi, "self.clip", -1) == 0, "clip 0 at tier 0");
	for (int i = 0; i < 800; i++) {
		b.clock.tick++; bust_stage_behaviours_tick(&st, &b, r, 2);
	}
	CHECK(bust_stage_script_eval(fi, "self.clip", -1) == 2, "clip 2 once a clip has ended at tier 2");
	bust_setup_free(&st);
	bust_gfx_destroy(r);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
