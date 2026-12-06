/* test_dangle_repeat.c — a dancer is posed the same by every draw of one game frame (FRIE's hair, KERY's, KITY's tail,
 * SYOW's springs: the dancers with dangling pieces).
 *
 * The game advances 50 frames a second; at a higher render rate one game frame is drawn several times, each posing the
 * dancers again. The dangling pieces step their tips once a game frame (dangle_frame); a repeated pose must not move
 * them (the repeats would aim from the tip just reset under the new axis, so at 144 Hz the hair alternated between two aims
 * and flickered). */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/model/model.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_assets *a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	static char const *const codes[][2] = { { "FRIE", "FRIE" }, { "KERY", "KERY" }, { "KITY", "KITY" }, { "SYOW", "SYOW" } };
	for (int c = 0; c < 4; c++) {
		char rel[64];
		snprintf(rel, sizeof rel, "PLAYER2/P_%sA2.DFS", codes[c][1]);
		size_t sz = 0;
		u8 const *cd = bust_assets_file(a, rel, &sz);
		dfs_archive ar;
		if (!cd || !dfs_open(&ar, cd, sz)) {
			printf("  %s: not on the disc\n", codes[c][0]); continue;
		}
		static bust_scene s;
		bust_scene_init(&s);
		bust_actor *const act = &s.actors[0];
		u32 e0s = 0, e1s = 0;
		u8 const *e0 = dfs_entry_data(&ar, 0, &e0s), *e1 = dfs_entry_data(&ar, 1, &e1s);
		CHECK(e0 && e1 && bust_mesh_load(&act->mesh, e0, e0s) && bust_anim_load(&act->anim, e1, e1s), "%s loads", codes[c][0]);
		snprintf(act->code, sizeof act->code, "%s", codes[c][0]);
		act->node_map = bust_char_node_map(codes[c][0], &act->node_map_count);
		bust_actor_rig_reset(act);
		act->place = mat_identity();
		act->place_valid = true;
		act->dangle_wind = true;
		int worst_node = -1;
		f32 worst = 0;
		for (u32 f = 0; f < 40; f++) {
			/* a dance clip, one game frame at a time, each drawn three times (144 Hz) */
			act->dangle_frame = f;
			act->dangle_ticks = f * 2;
			bust_actor_apply_pose(act, 2, (int)(f % 20), (int)(f % 20) + 1, 0.0f, 0x1000);
			static mat4 first[BUST_MAX_NODES];
			memcpy(first, act->pose, sizeof first);
			for (int rep = 0; rep < 2; rep++) {
				bust_actor_apply_pose(act, 2, (int)(f % 20), (int)(f % 20) + 1, 0.0f, 0x1000);
				for (int n = 0; n < act->mesh.node_count; n++) {
					for (int i = 0; i < 3; i++) {
						for (int j = 0; j < 4; j++) {
							f32 const d = fabsf(act->pose[n].m[i][j] - first[n].m[i][j]) / (j == 3 ? 4096.0f : 1.0f);
							if (d > worst) {
								worst = d; worst_node = n;
							}
						}
					}
				}
			}
		}
		printf("  %s: dangle ran %d; worst change between draws of one frame %g (node %d)\n", codes[c][0], act->dangle_valid, worst, worst_node);
		CHECK(act->dangle_valid, "%s's dangling pieces run", codes[c][0]);
		CHECK(worst < 1e-4f, "%s: a repeated pose moves node %d (%g)", codes[c][0], worst_node, worst);
		dfs_close(&ar);
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
