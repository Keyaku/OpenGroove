/* test_pose.c — the character's pose against the battle RAM's live state.
 *
 * The frozen battle RAM was captured mid-battle with clip 60 (the WAIT
 * idle) at keyframe 13, so its per-node matrices are the engine's own
 * ground truth. This test checks the engine's clip decode and its
 * placement matrix against them.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

/* The const VIEW @0x80061410 — the matrix the battle RAM was captured with. */
static mat4 ram_view(void)
{
	mat4 m = mat_identity();
	m.m[0][0] = 6150.0f / 4096.0f;
	m.m[1][1] = -1.0f;
	m.m[2][2] = -1.0f;
	m.m[1][3] = 752.0f;
	m.m[2][3] = 4000.0f;
	return m;
}

int main(int const argc, char **const argv)
{
	{
		/* the dancers' node maps are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	char const *const disc = argc > 1 ? argv[1] : ".";
	bust_assets *a = bust_assets_open(disc);
	if (!a) {
		printf("no disc\n"); return 1;
	}

	size_t sz = 0;
	u8 const *cd = bust_assets_file(a, "PLAYER2/P_FRIEA2.DFS", &sz);
	if (!cd) {
		printf("no character\n"); return 1;
	}
	dfs_archive ar;
	if (!dfs_open(&ar, cd, sz)) {
		printf("dfs_open failed\n"); return 1;
	}
	u32 e0s = 0, e1s = 0;
	u8 const *e0 = dfs_entry_data(&ar, 0, &e0s);
	u8 const *e1 = dfs_entry_data(&ar, 1, &e1s);
	if (!e0 || !e1) {
		printf("no entries\n"); return 1;
	}

	bust_scene s;
	bust_scene_init(&s);
	bust_actor *const act = &s.actors[0];
	bust_mesh_load(&act->mesh, e0, e0s);
	bust_anim_load(&act->anim, e1, e1s);
	act->node_map = bust_char_node_map("FRIE", &act->node_map_count);
	s.actor_count = 1;

	/* The RAM's capture: clip 60, keyframe 13. */
	bust_actor_apply_clip(act, 60, 13);

	/* The player 2 placement: node 0 on the RAM's A_POS (713, 765, 295) = placement + root x scale / 256, with the root
	 * of the posed key (this capture's A_FRAME is past the rendered pose; tests/test_dancer_pos.c checks the placement). */
	s32 r13[3];
	bust_anim_root(&act->anim.clips[60], 13, r13);
	mat4 const P = mat_mul(mat_translate(713.0f - (f32)r13[0] * 132.0f / 256.0f, 765.0f - (f32)r13[1] * 132.0f / 256.0f, 295.0f - (f32)r13[2] * 132.0f / 256.0f),
		mat_mul(mat_rotate_ps1(0, 0, 0),
			mat_scale(132.0f / 4096.0f, 132.0f / 4096.0f, 132.0f / 4096.0f)));
	mat4 const W = mat_mul(ram_view(), mat_mul(P, act->pose[0]));

	/* The RAM's node 0: node+0x6c R = (195, -5, 31, ...), T = (1070, -13,
	 * 3705). */
	CHECK(fabsf(W.m[0][3] - 1070) < 3, "node0 T.x %.1f", W.m[0][3]);
	printf("  node 0 T (%.1f, %.1f, %.1f), the RAM (1070, -13, 3705)\n", W.m[0][3], W.m[1][3], W.m[2][3]);
	CHECK(fabsf(W.m[1][3] + 13) < 1.5f, "node0 T.y %.1f", W.m[1][3]);
	CHECK(fabsf(W.m[2][3] - 3705) < 3, "node0 T.z %.1f", W.m[2][3]);
	CHECK(fabsf(W.m[0][0] * 4096 - 195) < 3, "node0 R00 %.1f", W.m[0][0] * 4096);
	CHECK(fabsf(W.m[0][1] * 4096 + 5) < 3, "node0 R01 %.1f", W.m[0][1] * 4096);
	CHECK(fabsf(W.m[0][2] * 4096 - 31) < 3, "node0 R02 %.1f", W.m[0][2] * 4096);

	/* Every body node against the RAM (player 2's WorkCel 0x801aec98, node + 0x6c R, + 0x80 T): each node's own vertices
	 * land on the screen where the real game's matrices put them (a misposed node shows as stray vertices). The ponytail
	 * nodes 21..25 carry no RAM matrix. */
	{
		char const *const rp = getenv("BUST_BATTLE_RAM");
		FILE *const f = rp ? fopen(rp, "rb") : NULL;
		static u8 ram[0x200000];
		if (f && fread(ram, 1, sizeof ram, f) == sizeof ram) {
			int worst_node = -1;
			f32 worst = 0;
			for (int n = 0; n < 21 && n < act->mesh.node_count; n++) {
				u8 const *const b = ram + (0x801aec98 & 0x1fffff) + n * 0x100;
				mat4 const Wn = mat_mul(ram_view(), mat_mul(P, act->pose[n]));
				f32 R[3][3], T[3];
				for (int i = 0; i < 3; i++) {
					T[i] = (f32)(s32)rd32(b + 0x80 + 4 * i);
					for (int j = 0; j < 3; j++) {
						R[i][j] = (f32)(s16)rd16(b + 0x6c + 2 * (i * 3 + j)) / 4096.0f;
					}
				}
				/* the node's own vertices through both, projected as the GTE does (H 384, centre 256, 128): pixels */
				f32 err = 0;
				for (u32 v = 0; v < act->mesh.layouts[n].vert_count; v++) {
					bust_svector const sv = bust_mesh_vert(&act->mesh, n, (int)v);
					f32 x[3] = { sv.x, sv.y, sv.z }, e[3], r[3];
					for (int i = 0; i < 3; i++) {
						e[i] = Wn.m[i][0] * x[0] + Wn.m[i][1] * x[1] + Wn.m[i][2] * x[2] + Wn.m[i][3];
						r[i] = R[i][0] * x[0] + R[i][1] * x[1] + R[i][2] * x[2] + T[i];
					}
					if (e[2] <= 0 || r[2] <= 0) {
						continue;
					}
					f32 const dx = 384.0f * (e[0] / e[2] - r[0] / r[2]), dy = 384.0f * (e[1] / e[2] - r[1] / r[2]);
					f32 const d = sqrtf(dx * dx + dy * dy);
					if (d > err) {
						err = d;
					}
				}
				printf("  node %2d: worst vertex %.2f px\n", n, err);
				if (err > worst) {
					worst = err; worst_node = n;
				}
			}
			CHECK(worst < 2.0f, "node %d is posed off the RAM's: a vertex %.2f px away", worst_node, worst);
			/* The clip headers' event records against the RAM's header table (player 2's CharStruct + 0x3710). */
			u32 const cs = 0x801aec98u - 0x14, hdrs = rd32(ram + ((cs + 0x3710) & 0x1fffff));
			int ev_bad = 0, ev_total = 0;
			for (int c = 0; c < act->anim.clip_count; c++) {
				u32 const h = rd32(ram + ((hdrs + 4 * (u32)c) & 0x1fffff));
				u32 const ev = h + 4 + 2 * (u32)rd16(ram + ((h + 2) & 0x1fffff));
				int k = 0;
				for (;; k++) {
					u16 const type = rd16(ram + ((ev + 6 * (u32)k) & 0x1fffff));
					if (type == 0 || k >= BUST_MAX_CLIP_EVENTS) {
						break;
					}
					ev_total++;
					if (k >= act->anim.clips[c].nevents || act->anim.clips[c].events[k].type != type ||
						act->anim.clips[c].events[k].frame != rd16(ram + ((ev + 6 * (u32)k + 2) & 0x1fffff)) ||
						act->anim.clips[c].events[k].arg != rd16(ram + ((ev + 6 * (u32)k + 4) & 0x1fffff))) {
						ev_bad++;
					}
				}
				if (k != act->anim.clips[c].nevents) {
					ev_bad++;
				}
			}
			printf("  clip events: %d records, %d differ from the RAM's headers\n", ev_total, ev_bad);
			CHECK(ev_total > 100 && ev_bad == 0, "the clip events: %d of %d differ", ev_bad, ev_total);
		} else {
			printf("  (no BUST_BATTLE_RAM: the per-node check is skipped)\n");
		}
		if (f) {
			fclose(f);
		}
	}

	/* The clip decode itself: 84 clips, each with 19 groups and 60
	 * channels (the root triple plus 57 euler values). */
	CHECK(act->anim.clip_count == 84, "clips %d", act->anim.clip_count);
	for (int c = 0; c < act->anim.clip_count; c++) {
		CHECK(act->anim.clips[c].nchannels == 60, "clip %d channels %d", c,
			act->anim.clips[c].nchannels);
		CHECK(act->anim.clips[c].keyframes > 1, "clip %d keyframes %u", c,
			act->anim.clips[c].keyframes);
	}

	/* The root translation at keyframe 13: the RAM's track-0 T = (7, 746, 59)
	 * is the decoded root divided by two. */
	s32 root[3];
	bust_anim_root(&act->anim.clips[60], 13, root);
	CHECK(fabsf((f32)root[0] * 0.5f - 7.0f) < 2, "root x %.1f", (f32)root[0] * 0.5f);
	CHECK(fabsf((f32)root[1] * 0.5f - 746.0f) < 2, "root y %.1f", (f32)root[1] * 0.5f);
	CHECK(fabsf((f32)root[2] * 0.5f - 59.0f) < 2, "root z %.1f", (f32)root[2] * 0.5f);

	dfs_close(&ar);
	bust_scene_free(&s);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
