/* test_mesh_threads.c — a mesh's faces shared between threads (app/scene.c emit_mesh, bust_scene_set_mesh_threads): a
 * battle's frames on three stages are the same pixels with one thread and with two, three and four; and nothing the mesh
 * pass keeps between draws (the decoded faces, each thread's cache, the pieces' polygons) outlives the round.
 *   build/test_test_mesh_threads <disc tree>   (skips without one) */
#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "testutil.h"

#define W 512
#define H 256
enum { FRAMES = 4 };

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

/* The round's frames at ticks 150, 300, 450 and 600 into `out` (FRAMES x W x H); false when the round does not load. */
static bool frames(bust_assets *const as, char const *const stage, char const *const dancer, int const depth, u32 *const out)
{
	bust_renderer *const r = bust_gfx_create(W, H);
	if (depth) {
		bust_gfx_set_depth_mode(r, BUST_DEPTH_BUFFER);
	}
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	bust_battle_start(&b, as, 7, bust_roster_id(dancer), 1, bust_chart_stage_of(stage));
	bust_scene_init(&scn);
	bust_setup_init(&s, as, r, &scn);
	if (!bust_setup_load_round(&s, &b)) {
		bust_gfx_destroy(r); return false;
	}
	b.autoplay = 1;
	for (int t = 1, k = 0; t <= 150 * FRAMES; t++) {
		bust_battle_tick(&b);
		bust_setup_pose_dancers(&s, &b);
		bust_setup_step_camera(&s, 1);
		if (t % 10) {
			continue;
		}
		bust_gfx_begin(r, 0);
		bust_scene_render(&scn, r);
		bust_setup_draw_attacks(&s, r, &b);
		bust_gfx_end(r);
		if (t % 150 == 0) {
			memcpy(out + (size_t)k++ * W * H, bust_gfx_pixels(r), (size_t)W * H * sizeof(u32));
		}
	}
	size_t const kept = bust_scene_mesh_bytes();
	bust_setup_round_out(&s);
	CHECK(kept > 0 && !bust_scene_mesh_bytes(), "%s: the round's mesh lists go with it (%zu bytes in play, %zu after it)", stage, kept, bust_scene_mesh_bytes());
	bust_setup_free(&s);
	bust_gfx_destroy(r);
	return true;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_mesh_threads: no disc tree, skipped\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("test_mesh_threads: no content, skipped\n"); return 0;
	}
	static char const *const stage[] = { "HIRO", "KAPO", "FRIE" };
	static char const *const dancer[] = { "FRIE", "HEAT", "HIRO" };
	size_t const n = (size_t)FRAMES * W * H;
	u32 *const one = bust_alloc(n * sizeof(u32)), *const many = bust_alloc(n * sizeof(u32));
	if (!one || !many) {
		return 1;
	}
	for (size_t k = 0; k < sizeof stage / sizeof stage[0]; k++) {
		int const depth = (int)(k & 1);
		bust_scene_set_mesh_threads(1);
		if (!frames(as, stage[k], dancer[k], depth, one)) {
			printf("  %s: no round, skipped\n", stage[k]); continue;
		}
		size_t lit = 0;
		for (size_t i = 0; i < n; i++) {
			lit += (one[i] & 0xffffff) != 0;
		}
		CHECK(lit > n / 4, "%s: the frames are drawn (%zu of %zu pixels lit)", stage[k], lit, n);
		for (int threads = 2; threads <= 4; threads++) {
			bust_scene_set_mesh_threads(threads);
			CHECK(frames(as, stage[k], dancer[k], depth, many), "%s: the round with %d threads", stage[k], threads);
			size_t diff = 0;
			for (size_t i = 0; i < n; i++) {
				diff += one[i] != many[i];
			}
			CHECK(diff == 0, "%s: %d threads draw one thread's pixels (%zu differ)", stage[k], threads, diff);
		}
	}
	bust_scene_set_mesh_threads(0);
	bust_free(one);
	bust_free(many);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
