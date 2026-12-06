/* test_stage.c — validates the stage loader against the disc data. */
#include <stdio.h>
#include <string.h>

#include "../src/format/assets.h"
#include "../src/model/stage.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	char const *const disc = argc > 1 ? argv[1] : ".";
	char const *const code = argc > 2 ? argv[2] : "FRIE";

	bust_assets *const a = bust_assets_open(disc);
	if (!a) {
		printf("no assets\n"); return 1;
	}

	char const *const path = bust_assets_stage_path(a, code);
	bust_archive *const ar = bust_assets_archive(a, path);
	if (!ar) {
		printf("no %s\n", path); return 1;
	}

	bust_stage st;
	CHECK(bust_stage_load(&st, ar), "stage load");
	printf("%s: %u archive entries\n", path, bust_archive_count(ar));
	printf("  TIMs: %d  mesh nodes: %d  type1: %d  shade: %d\n",
		st.tim_count, st.mesh.node_count, st.mesh.type1_count, st.mesh.shade_count);
	printf("  camera: %s", st.has_cam ? "yes" : "no");
	if (st.has_cam) {
		for (u32 i = 0; i < st.cam.count; i++) {
			printf(" [sec%u: %u recs flags=%#x]", i, st.cam.sections[i].record_count,
				st.cam.sections[i].flags);
		}
	}
	printf("\n");

	for (int i = 0; i < st.tim_count; i++) {
		printf("  tim[%d] res=%u\n", i, st.tims[i].res_index);
	}

	/* Camera sampling sanity. */
	if (st.has_cam) {
		vec3 eye, tgt;
		f32 roll = 0;
		CHECK(bust_cam_sample(&st.cam, 0, 0.0f, &eye, &tgt, &roll), "cam sample 0");
		printf("  cam[0] t=0 eye=(%d,%d,%d) target=(%d,%d,%d) roll=%d\n",
			(int)eye.x, (int)eye.y, (int)eye.z, (int)tgt.x, (int)tgt.y, (int)tgt.z, (int)roll);
		CHECK(bust_cam_sample(&st.cam, 0, 1.0f, &eye, &tgt, &roll), "cam sample 1");
		printf("  cam[0] t=1 eye=(%d,%d,%d) target=(%d,%d,%d)\n",
			(int)eye.x, (int)eye.y, (int)eye.z, (int)tgt.x, (int)tgt.y, (int)tgt.z);
	}

	bust_stage_free(&st);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
