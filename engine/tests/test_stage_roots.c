/* test_stage_roots.c — the stage context's per-root arrays (+0x14 matrices, +0x18 translations, +0x1c scales) are indexed by
 * the root chain (node 0, then root_link), not by node: KERY's ring, HAM's seven tier-2 props and GAS's beams by root slot. */
#include <stdio.h>

#include "../src/format/assets.h"
#include "../src/model/stage.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bool load(bust_assets *const a, char const *const code, bust_stage *const s)
{
	return bust_stage_load(s, bust_assets_archive(a, bust_assets_stage_path(a, code)));
}

int main(int const argc, char **const argv)
{
	printf("test: the stages' root slots\n");
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_stage s;
	if (!a || !load(a, "KERY", &s)) {
		printf("no KERY stage; skipped\nOK\n"); return 0;
	}
	for (int k = 1; k <= 6; k++) {
		CHECK(bust_mesh_root_node(&s.mesh, k) == 6 + k, "KERY slot %d is node %d", k, bust_mesh_root_node(&s.mesh, k));
	}
	CHECK(bust_mesh_root_node(&s.mesh, 0) == 0, "KERY slot 0 is node 0");
	CHECK(load(a, "HAM", &s), "HAM loads");
	for (int k = 1; k <= 7; k++) {
		CHECK(bust_mesh_root_node(&s.mesh, k) == 10 + k, "HAM slot %d is node %d", k, bust_mesh_root_node(&s.mesh, k));
	}
	CHECK(load(a, "GAS", &s), "GAS loads");
	for (int k = 12; k <= 15; k++) {
		CHECK(bust_mesh_root_node(&s.mesh, k) == k, "GAS slot %d is node %d", k, bust_mesh_root_node(&s.mesh, k));
	}
	CHECK(bust_mesh_root_node(&s.mesh, 0) == 0, "GAS slot 0 (the spotlights' turn, 0x801e24cc) is node 0");
	CHECK(bust_mesh_root_node(&s.mesh, 1000) == -1, "past the chain");
	bust_assets_close(a);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
