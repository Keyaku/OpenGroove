/* test_pose_blend.c — the crossfade with the last pose counts game frames, not calls (scene.h blend_clock).
 *
 * The original blends the sampled pose into its last output once a game frame by the capped weight (A_BLEND; an armed
 * miss's 0x200 moves the pose 1/8 of the way a frame). The engine poses every drawn frame: FRIE posed once a game frame
 * without the clock (the original's count), at every tick and at six calls a tick (144 Hz drawing) with it must hold the
 * same pose after every game frame of a capped crossfade, and the weight must not run faster than the original's. */
#include <math.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/model/model.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bool load_dancer(bust_assets *a, bust_actor *const act)
{
	size_t sz = 0;
	u8 const *cd = bust_assets_file(a, "PLAYER2/P_FRIEA2.DFS", &sz);
	dfs_archive ar;
	if (!cd || !dfs_open(&ar, cd, sz)) {
		return false;
	}
	u32 e0s = 0, e1s = 0;
	u8 const *e0 = dfs_entry_data(&ar, 0, &e0s), *e1 = dfs_entry_data(&ar, 1, &e1s);
	bool const ok = e0 && e1 && bust_mesh_load(&act->mesh, e0, e0s) && bust_anim_load(&act->anim, e1, e1s);
	dfs_close(&ar);
	snprintf(act->code, sizeof act->code, "FRIE");
	act->node_map = bust_char_node_map("FRIE", &act->node_map_count);
	return ok;
}

static f32 pose_diff(bust_actor const *const x, bust_actor const *const y)
{
	f32 worst = 0.0f;
	for (int n = 0; n < x->mesh.node_count; n++) {
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				f32 const d = fabsf(x->rot_out[n].m[i][j] - y->rot_out[n].m[i][j]);
				if (d > worst) {
					worst = d;
				}
			}
		}
	}
	return worst;
}

int main(int const argc, char **const argv)
{
	printf("test: the crossfade counts game frames\n");
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	static bust_actor orig, per_tick, fast;
	CHECK(load_dancer(a, &orig) && load_dancer(a, &per_tick) && load_dancer(a, &fast), "FRIE loads");
	if (failures) {
		return 1;
	}
	int const from = 60, to = 5, cap = 0x200;   /* the idle's clip, then a letter move under an armed miss's cap */
	bust_actor *const all[3] = { &orig, &per_tick, &fast };
	for (int k = 0; k < 3; k++) {
		all[k]->blend_clock = k > 0;
		all[k]->blend_tick = 0;
		bust_actor_apply_pose(all[k], from, 0, 0, 0.0f, 0x1000);   /* at rest on the idle */
	}
	f32 worst = 0.0f, start = pose_diff(&orig, &orig);
	(void)start;
	for (int frame = 1; frame <= 24; frame++) {
		int const f = frame % orig.anim.clips[to].keyframes;
		bust_actor_apply_pose(&orig, to, f, f, 0.0f, cap);   /* the original: once a game frame */
		for (int t = 0; t < 2; t++) {
			u32 const tick = (u32)(2 * frame + t);   /* game frame `frame` is ticks 2 frame and 2 frame + 1 */
			per_tick.blend_tick = tick;
			bust_actor_apply_pose(&per_tick, to, f, f, 0.0f, cap);
			for (int c = 0; c < 6; c++) {
				fast.blend_tick = tick; bust_actor_apply_pose(&fast, to, f, f, 0.0f, cap);
			}
		}
		f32 const d1 = pose_diff(&orig, &per_tick), d2 = pose_diff(&orig, &fast);
		if (d1 > worst) {
			worst = d1;
		}
		if (d2 > worst) {
			worst = d2;
		}
	}
	CHECK(worst < 2e-3f, "posed every tick and six times a tick, the pose after each game frame is the original's (worst %.5f)", worst);
	/* and it lags as the original's: after 8 game frames at 1/8 a frame the pose is still well short of the clip's */
	static bust_actor target;
	CHECK(load_dancer(a, &target), "FRIE loads");
	int const f8 = 24 % orig.anim.clips[to].keyframes;
	bust_actor_apply_pose(&target, to, f8, f8, 0.0f, 0x1000);
	CHECK(pose_diff(&fast, &target) > 0.01f, "the capped crossfade still lags the clip (%.4f)", pose_diff(&fast, &target));

	/* Drawn between ticks (scene.h draw_sub): draws in between leave each tick's output as without them, and a draw just
	 * before the next tick shows that tick's output. Per tick (the smooth presets), the clip's frame stepping a key a tick
	 * and the draws sampling it part of the way to the next. */
	{
		static bust_actor plain, drawn, probe;
		CHECK(load_dancer(a, &plain) && load_dancer(a, &drawn) && load_dancer(a, &probe), "FRIE loads");
		bust_actor *const two[2] = { &plain, &drawn };
		for (int k = 0; k < 2; k++) {
			two[k]->blend_clock = two[k]->blend_per_tick = true;
			two[k]->blend_tick = 0;
			bust_actor_apply_pose(two[k], from, 0, 0, 0.0f, 0x1000);
		}
		int const len = (int)plain.anim.clips[to].keyframes;
		f32 tick_worst = 0.0f, edge_worst = 0.0f;
		for (u32 tick = 1; tick <= 30; tick++) {
			int const f = (int)tick % len, fn = (int)(tick + 1) % len;
			plain.blend_tick = drawn.blend_tick = tick;
			bust_actor_apply_pose(&plain, to, f, f, 0.0f, cap);
			for (int c = 1; c <= 5; c++) {   /* five draws in the tick, at 1/6 .. 5/6 */
				drawn.draw_sub = (f32)c / 6.0f;
				drawn.draw_f0 = f; drawn.draw_f1 = fn; drawn.draw_frac = (f32)c / 6.0f;
				bust_actor_apply_pose(&drawn, to, f, f, 0.0f, cap);
			}
			f32 const d = pose_diff(&plain, &drawn);
			if (d > tick_worst) {
				tick_worst = d;
			}
			/* a draw at 0.999 against the next tick's output (the probe: the plain actor's state, then the next tick) */
			probe = plain;
			probe.draw_sub = 0.999f;
			probe.draw_f0 = f; probe.draw_f1 = fn; probe.draw_frac = 0.999f;
			bust_actor_apply_pose(&probe, to, f, f, 0.0f, cap);
			mat4 drawn_rot[BUST_MAX_NODES];
			for (int n = 0; n < probe.mesh.node_count; n++) {
				drawn_rot[n] = probe.pose[n];
			}
			probe = plain;
			probe.blend_tick = tick + 1;
			bust_actor_apply_pose(&probe, to, fn, fn, 0.0f, cap);
			for (int n = 0; n < probe.mesh.node_count; n++) {
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 3; j++) {
						f32 const e = fabsf(drawn_rot[n].m[i][j] - probe.pose[n].m[i][j]);
						if (e > edge_worst) {
							edge_worst = e;
						}
					}
				}
			}
		}
		CHECK(tick_worst < 1e-5f, "draws between ticks leave each tick's output as it was (worst %.6f)", tick_worst);
		CHECK(edge_worst < 2e-2f, "a draw just before a tick shows that tick's pose (worst %.5f)", edge_worst);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
