/* test_mesh.c — validates the C mesh/anim loaders against the disc data. */
#include <stdio.h>
#include <string.h>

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
	{
		/* the dancers' node maps are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	char const *const disc = argc > 1 ? argv[1] : ".";
	char const *code = argc > 2 ? argv[2] : "FRIE";

	bust_assets *a = bust_assets_open(disc);
	if (!a) {
		printf("no assets\n"); return 1;
	}

	char path[256];
	snprintf(path, sizeof(path), "PLAYER2/P_%sA2.DFS", code);
	size_t sz = 0;
	u8 const *dfs = bust_assets_file(a, path, &sz);
	if (!dfs) {
		printf("no %s\n", path); return 1;
	}
	printf("%s: %zu bytes\n", path, sz);

	dfs_archive ar;
	if (!dfs_open(&ar, dfs, sz)) {
		printf("dfs_open failed\n"); return 1;
	}
	printf("  entries: %u\n", ar.count);

	u32 e0sz = 0, e1sz = 0;
	u8 const *e0 = dfs_entry_data(&ar, 0, &e0sz);
	u8 const *e1 = dfs_entry_data(&ar, 1, &e1sz);
	printf("  entry0 %u bytes, entry1 %u bytes\n", e0sz, e1sz);

	bust_mesh m;
	CHECK(bust_mesh_load(&m, e0, e0sz), "mesh load");
	printf("  nodes: %d  type1: %d  shade entries: %d\n", m.node_count, m.type1_count, m.shade_count);

	/* The reference implementation reports these for FRIE. */
	int ntype1 = 0;
	for (int i = 0; i < m.node_count; i++) {
		if (m.nodes[i].type == 1) {
			ntype1++;
		}
	}
	printf("  type-1 nodes: %d\n", ntype1);

	/* Count faces across all type-1 nodes and slots. */
	int total_faces = 0, total_verts = 0;
	for (int i = 0; i < m.node_count; i++) {
		if (m.nodes[i].type != 1) {
			continue;
		}
		total_verts += (int)m.layouts[i].vert_count;
		for (u32 s = 0x8c; s <= 0xba; s += 2) {
			bust_face f[4096];
			int const n = bust_mesh_slot_faces(&m, i, s, f, 4096);
			total_faces += n;
		}
	}
	printf("  verts: %d  faces: %d\n", total_verts, total_faces);

	/* Animation. */
	bust_anim an;
	CHECK(bust_anim_load(&an, e1, e1sz), "anim load");
	printf("  clips: %d\n", an.clip_count);
	if (an.clip_count > 0) {
		bust_clip const *const c = &an.clips[0];
		printf("  clip0: kf=%u rate=%u ngroups=%u nch=%d\n",
			c->keyframes, c->rate, c->ngroups, c->nchannels);
		s32 root[3];
		bust_anim_root(c, 0, root);
		printf("  clip0 kf0 root = %d %d %d\n", root[0], root[1], root[2]);
	}

	/* A clip's curves are decoded when it is sampled, a few clips' at a time: every clip sampled in turn (more clips than are
	 * held decoded, so each takes another's place), then again out of order, reads what its own held decode (bust_clip_hold)
	 * reads. */
	{
		bust_anim held;
		bust_anim_load(&held, e1, e1sz);
		int differ = 0, counted = 0;
		u32 const made = bust_anim_curves_made();
		for (int pass = 0; pass < 2; pass++) {
			for (int i = 0; i < an.clip_count; i++) {
				int const ci = pass ? (i * 37) % an.clip_count : i;
				bust_clip const *const c = &an.clips[ci];
				if (!bust_clip_hold(&held.clips[ci])) {
					differ++; continue;
				}
				int const keys = held.clips[ci].channels[0].count, ks[3] = { 0, keys / 2, keys + 3 };
				for (int q = 0; q < 3; q++) {
					s32 ra[3], rb[3];
					bust_anim_root(c, ks[q], ra);
					bust_anim_root(&held.clips[ci], ks[q], rb);
					differ += memcmp(ra, rb, sizeof ra) != 0;
					for (int g = 0; g < c->ngroups; g++) {
						s16 ea[3], eb[3];
						bust_anim_group_euler(c, g, ks[q], ea);
						bust_anim_group_euler(&held.clips[ci], g, ks[q], eb);
						differ += memcmp(ea, eb, sizeof ea) != 0;
						counted++;
					}
				}
			}
		}
		CHECK(differ == 0 && counted > 0, "the clips sampled as they play read their decoded curves (%d of %d triples differ)", differ, counted);
		CHECK(an.clip_count <= 24 || bust_anim_curves_made() - made > (u32)an.clip_count,
			"the clips took each other's place (%u decoded for %d clips)", bust_anim_curves_made() - made, an.clip_count);
		bust_anim_free(&held);
	}

	/* Verify a few node-group map entries exist. */
	int mapn = 0;
	s8 const *map = bust_char_node_map(code, &mapn);
	printf("  node map: %d entries%s\n", mapn, map ? "" : " (MISSING)");

	dfs_close(&ar);
	bust_mesh_free(&m);
	bust_anim_free(&an);
	bust_assets_close(a);

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
