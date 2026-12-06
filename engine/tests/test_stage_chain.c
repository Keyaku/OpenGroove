/* test_stage_chain.c — the stage's integer matrix chain (model.c compute_world, fcn.8002dd20: RotMatrix, CompMatrix
 * 0x8004acc0, ScaleMatrix 0x8001e1c4) against the frozen battle RAM's stage nodes (FRIE): every node's node+0x2c
 * (9 s16, pad, 3 s32), word for word. Nodes 20..22 are the rocking nodes (wind_show), posed by the overlay at that frame.
 * BUST_DOORS_RAM: a RAM of stage 10 at the top tier (battle_dump.lua BD_RAMS, the tier poked to 2): its twelve panels
 * (nodes 35, 32, ..., 2) hinged at the overlay's angle (0x801e4748) by bust_mesh_gte_hinge_x, nodes 4..22 word for word
 * (the original builds a node's matrix only when it draws it: at the default camera nodes 1..3 and 23..36 keep stale or
 * never-written words). */
#include <stdlib.h>

#include "../src/model/stage.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u8 *ram;
static u32 at(u32 const a) { return a & 0x1fffff; }

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_archive *const ar = a ? bust_assets_archive(a, "STAGEE/ST_FRIE.DFS") : NULL;
	if (!ar) {
		printf("no STAGEE/ST_FRIE.DFS; skipped\nOK\n"); return 0;
	}
	char full[1024];
	char const *const ram_path = bust_test_ram_path(full, sizeof(full));
	FILE *const f = ram_path ? fopen(ram_path, "rb") : NULL;
	if (!f) {
		printf("no battle RAM; skipped\nOK\n"); return 0;
	}
	ram = bust_alloc(0x200000);
	size_t got = fread(ram, 1, 0x200000, f);
	fclose(f);
	CHECK(got == 0x200000, "the RAM is %zu bytes", got);
	static bust_stage st;
	CHECK(bust_stage_load(&st, ar), "FRIE loads");
	u32 ctx = rd32(ram + at(0x80097a2c)), nodes = rd32(ram + at(ctx + 0xc));
	int exact = 0, total = 0, worst = 0, worst_node = -1;
	for (int n = 0; n < st.mesh.node_count; n++) {
		if (n >= 20 && n <= 22) {
			continue;
		}
		u8 const *const m = ram + at(nodes + (u32)n * 0x100 + 0x2c);
		bust_gte_matrix const *const g = &st.mesh.gworld[n];
		int d = 0;
		for (int i = 0; i < 9; i++) {
			int const e = abs((s16)rd16(m + 2 * i) - g->r[i / 3][i % 3]);
			if (e > d) {
				d = e;
			}
		}
		for (int i = 0; i < 3; i++) {
			int const e = abs((s32)rd32(m + 0x14 + 4 * i) - g->t[i]);
			if (e > d) {
				d = e;
			}
		}
		total++;
		if (!d) {
			exact++;
		} else {
			printf("  node %d: off by up to %d\n", n, d);
		}
		if (d > worst) {
			worst = d; worst_node = n;
		}
	}
	printf("  %d of %d stage nodes word-exact (worst %d, node %d)\n", exact, total, worst, worst_node);
	CHECK(total > 0 && exact == total, "every stage node's integer chain equals the RAM's node+0x2c");
	char const *const dp = getenv("BUST_DOORS_RAM");
	FILE *const df = dp && *dp ? fopen(dp, "rb") : NULL;
	if (df) {
		got = fread(ram, 1, 0x200000, df);
		fclose(df);
		bust_content_ensure_default(a);
		char path[64];
		snprintf(path, sizeof path, "STAGEE/ST_%s.DFS", bust_stage_code(10));
		bust_archive *const dar = bust_assets_archive(a, path);
		static bust_stage ds;
		CHECK(got == 0x200000 && dar && bust_stage_load(&ds, dar), "stage 10 (%s) and its RAM load", path);
		s32 const angle = (s16)rd16(ram + at(0x801e4748));
		static bust_gte_matrix hw[BUST_MAX_NODES];
		static bool hset[BUST_MAX_NODES];
		for (int n = 0x23; n >= 2; n -= 3) {
			bust_mesh_gte_hinge_x(&ds.mesh, n, angle, hw, hset);
		}
		ctx = rd32(ram + at(0x80097a2c));
		nodes = rd32(ram + at(ctx + 0xc));
		int dex = 0, dtot = 0, dhinged = 0;
		for (int n = 4; n <= 22 && n < ds.mesh.node_count; n++) {
			u8 const *const m = ram + at(nodes + (u32)n * 0x100 + 0x2c);
			bust_gte_matrix const *const g = hset[n] ? &hw[n] : &ds.mesh.gworld[n];
			int d = 0;
			for (int i = 0; i < 9; i++) {
				int const e = abs((s16)rd16(m + 2 * i) - g->r[i / 3][i % 3]);
				if (e > d) {
					d = e;
				}
			}
			for (int i = 0; i < 3; i++) {
				int const e = abs((s32)rd32(m + 0x14 + 4 * i) - g->t[i]);
				if (e > d) {
					d = e;
				}
			}
			dtot++;
			dhinged += hset[n];
			if (!d) {
				dex++;
			} else {
				printf("  doors: node %d%s off by up to %d\n", n, hset[n] ? " (hinged)" : "", d);
			}

		}
		printf("  doors at angle %d: %d of %d nodes word-exact (%d hinged)\n", angle, dex, dtot, dhinged);
		CHECK(dex == dtot, "every node of the open doors equals the RAM's node+0x2c");
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
