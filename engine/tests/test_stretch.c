/* test_stretch.c — no character face stretches far past its rest shape in any clip.
 *
 * Each dancer is posed through every keyframe of its 84 clips (and the half-way point between keyframes, the blend the
 * battle draws). For every face the longest edge is compared with the same edge in the rest pose: a vertex taken from the
 * wrong node, or a node posed elsewhere, shows as a face many times its rest size (the "stray vertex" look). Joints bend
 * faces that straddle two nodes, so the bound is generous: the body's joints reach about 13.5x at the most extreme
 * keyframes (the pose matches the battle RAM and the mesh the real packets, test_pose and tools/stage/match_stage_packets.py
 * style checks); the second root's chain, drawn at rest, would reach 30..145x.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/model/hand_swaps.h"
#include "../src/model/model.h"
#include "../src/script/content.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

typedef struct {
	bust_mesh const *m;
	mat4 const *rest;
	f32 worst;
	int worst_node, worst_slot, worst_prim;
	int over;        /* faces past the bound */
	f32 floor_len;   /* rest edges shorter than this are not judged (degenerate slivers) */
	f32 scale;       /* the pose's overall size against the rest (the rest world carries the root's 0.375) */
	f32 *ratios;     /* pass 1: every judged edge's ratio, for the median */
	int nratios, cap;
	int pass;
} stretch_ctx;

static f32 dist(vec3 a, vec3 const b)
{
	f32 const dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

#define BOUND 3.0f

static void on_face(bust_mesh_face const *const f, void *const user)
{
	stretch_ctx *c = (stretch_ctx *)user;
	if (f->part) {
		return;
	}
	f32 worst = 0;
	for (int k = 0; k < f->nverts; k++) {
		int j = (k + 1) % f->nverts;
		vec3 const ra = mat_transform_point(c->rest[f->vnode[k]], f->local[k]);
		vec3 const rb = mat_transform_point(c->rest[f->vnode[j]], f->local[j]);
		f32 const rl = dist(ra, rb);
		if (rl < c->floor_len) {
			continue;
		}
		f32 r = dist(f->pos[k], f->pos[j]) / rl;
		if (c->pass == 0) {
			if (c->nratios < c->cap) {
				c->ratios[c->nratios++] = r;
			}
			continue;
		}
		r /= c->scale;
		if (r > worst) {
			worst = r;
		}
	}
	if (c->pass == 0) {
		return;
	}
	if (worst > BOUND) {
		c->over++;
	}
	if (worst > c->worst) {
		c->worst = worst; c->worst_node = f->node; c->worst_slot = f->slot; c->worst_prim = f->prim;
	}
}

static void check_dancer(bust_assets *a, char const *const code)
{
	char path[64];
	snprintf(path, sizeof path, "PLAYER2/P_%.4s%sA2.DFS", code, strlen(code) == 3 ? "_" : "");
	size_t sz = 0;
	u8 const *cd = bust_assets_file(a, path, &sz);
	if (!cd) {
		printf("  %s: no file\n", code); return;
	}
	dfs_archive ar;
	if (!dfs_open(&ar, cd, sz)) {
		printf("  %s: dfs_open failed\n", code); return;
	}
	u32 e0s = 0, e1s = 0;
	u8 const *e0 = dfs_entry_data(&ar, 0, &e0s);
	u8 const *e1 = dfs_entry_data(&ar, 1, &e1s);
	static bust_scene s;
	bust_scene_init(&s);
	bust_actor *act = &s.actors[0];
	if (!e0 || !e1 || !bust_mesh_load(&act->mesh, e0, e0s) || !bust_anim_load(&act->anim, e1, e1s)) {
		printf("  %s: no mesh or clips\n", code);
		dfs_close(&ar);
		return;
	}
	act->node_map = bust_char_node_map(code, &act->node_map_count);
	snprintf(act->code, sizeof act->code, "%s", code);
	s.actor_count = 1;

	/* parents before children in index order: the pose accumulates by index */
	for (int n = 0; n < act->mesh.node_count; n++) {
		CHECK(act->mesh.nodes[n].parent < n, "%s: node %d's parent %d comes after it", code, n, act->mesh.nodes[n].parent);
	}

	static bool hide[BUST_MAX_NODES];
	int const hidden = bust_char_hidden_nodes(&act->mesh, code, hide);
	static mat4 rest[BUST_MAX_NODES];
	for (int n = 0; n < act->mesh.node_count; n++) {
		rest[n] = bust_mesh_world(&act->mesh, n);
	}
	static f32 ratios[1 << 16];
	stretch_ctx c = { &act->mesh, rest, 0, -1, 0, 0, 0, 8.0f, 1.0f, ratios, 0, 1 << 16, 0 };
	/* the overall scale: the median edge ratio of the first clip's first keyframe */
	bust_actor_apply_pose(act, 0, 0, 0, 0.0f, 0x1000);
	bust_mesh_faces(&act->mesh, act->pose, NULL, hide, on_face, &c);
	for (int i = 1; i < c.nratios; i++) {
		f32 const v = ratios[i]; int j = i;
		while (j > 0 && ratios[j - 1] > v) {
			ratios[j] = ratios[j - 1]; j--;
		}
		ratios[j] = v;
	}
	c.scale = c.nratios ? ratios[c.nratios / 2] : 1.0f;
	c.pass = 1;
	int worst_clip = -1, worst_kf = -1, swaps = 0;
	for (int clip = 0; clip < act->anim.clip_count; clip++) {
		int const nk = (int)act->anim.clips[clip].keyframes;
		for (int kf = 0; kf < nk; kf++) {
			for (int half = 0; half < 2; half++) {
				if (half && kf + 1 >= nk) {
					continue;
				}
				act->rot_valid = false;
				bust_actor_apply_pose(act, clip, kf, half ? kf + 1 : kf, half ? 0.5f : 0.0f, 0x1000);
				/* the alternate parts the clip's events have swapped in are drawn in place of the default ones (scene.c) */
				bool vis[BUST_MAX_NODES];
				memcpy(vis, hide, sizeof vis);
				for (int p = 0; p < act->mesh.node_count; p++) {
					int const alt = act->hand_alt[p], d = alt ? bust_hand_default(code, p) : -1;
					if (d >= 0 && alt < act->mesh.node_count) {
						vis[alt] = false; vis[d] = true; swaps++;
					}
				}
				f32 const before = c.worst;
				bust_mesh_faces(&act->mesh, act->pose, NULL, vis, on_face, &c);
				if (c.worst > before) {
					worst_clip = clip; worst_kf = kf;
				}
			}
		}
	}
	printf("  %s: (%d hidden, %d poses with a part swapped in, scale %.3f) worst face %.2fx rest (node %d slot %#x prim %d, clip %d kf %d), %d faces past %.0fx\n", code, hidden, swaps, c.scale, c.worst,
		c.worst_node, c.worst_slot, c.worst_prim, worst_clip, worst_kf, c.over, BOUND);
	CHECK(c.worst < 16.0f, "%s: a face stretches to %.2fx its rest size", code, c.worst);
	bust_scene_free(&s);
	dfs_close(&ar);
}

int main(int const argc, char **const argv)
{
	{
		/* the hand swaps are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	char const *const disc = argc > 1 ? argv[1] : ".";
	bust_assets *const a = bust_assets_open(disc);
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	static char const *codes[] = { "HEAT", "STRI", "FRIE", "HAM", "KERY", "SYOW", "PINK", "KITY", "HIRO", "GAS", "KAPO", "ROBO", "PET", "SHOP" };
	for (unsigned i = 0; i < sizeof codes / sizeof codes[0]; i++) {
		check_dancer(a, codes[i]);
	}
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
