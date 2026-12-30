/* test_stage_layers.c — a stage's layers (data/stages [layer], scene.h bust_scene.layers): a node painted under its own
 * object's nodes under the REFINED depth. HAM's bins: the original's sort paints a bin's dark inside (node 35 / 34) over
 * its front from above (.claude/docs/Rendering.md "Layers"). Here: the content's layers, and HAM's stage from above the
 * right bin drawn sorted, refined and depth-buffered: the refined picture is much nearer the depth-buffered one, the
 * sort's is the same with and without the layers, and the refined one without them is the sort's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/format/assets.h"
#include "../src/gfx/gfx.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

#define W 512
#define H 256

static void render(bust_scene *const sc, bust_renderer *const r, bust_depth_mode const mode, u32 *const out)
{
	bust_gfx_set_depth_mode(r, mode);
	bust_gfx_begin(r, 0xff000000u);
	bust_scene_render(sc, r);
	bust_gfx_end(r);
	memcpy(out, bust_gfx_pixels(r), sizeof(u32) * W * H);
}

static int differ(u32 const *const a, u32 const *const b)
{
	int n = 0;
	for (int i = 0; i < W * H; i++) {
		n += a[i] != b[i];
	}
	return n;
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_content const *const c = bust_content_get();
	int ham = -1, others = 0;
	for (int i = 0; i < c->stage_count; i++) {
		if (!strcmp(bust_content_stage_def(c, i)->code, "HAM")) {
			ham = i;
		} else {
			others += bust_content_stage_def(c, i)->layer_count;
		}
	}
	CHECK(ham >= 0 && bust_content_stage_def(c, ham)->layer_count == 2 && others == 0, "HAM's stage has two layers, no other stage any");
	if (ham < 0) {
		printf("FAILURES\n"); return 1;
	}
	CHECK(bust_content_stage_def(c, ham)->layers[0].under == 35 && bust_content_stage_def(c, ham)->layers[0].over_count == 3 && bust_content_stage_def(c, ham)->layers[0].over[0] == 22,
		"the right bin's inside (35) under its body, flap and lid");
	CHECK(bust_content_stage_def(c, ham)->layers[1].under == 34 && bust_content_stage_def(c, ham)->layers[1].over_count == 3 && bust_content_stage_def(c, ham)->layers[1].over[0] == 24,
		"the left bin's inside (34) under its body, flap and lid");

	bust_renderer *const r = bust_gfx_create(W, H);
	static bust_scene sc;
	static bust_battle_state b;
	static bust_battle_setup st;
	static u32 sorted[W * H], refined[W * H], buffered[W * H], plain[W * H];
	bust_scene_init(&sc);
	bust_setup_init(&st, a, r, &sc);
	st.have_cam_override = true;   /* from above the right bin, 1500 units out */
	static f32 const cam[6] = { 2590, 1500, -2750, 2590, 520, -4250 };
	memcpy(st.cam_override, cam, sizeof cam);
	bust_battle_start(&b, a, 7, 0, 1, ham);
	CHECK(bust_setup_load_round(&st, &b), "HAM's round loads");
	sc.dancers_hidden = true;
	CHECK(sc.layers.count == 2 && sc.layers.under[0] == 35 && sc.layers.of[22] == 0 && sc.layers.of[23] == 0 && sc.layers.of[27] == 0
		&& sc.layers.of[28] == 1 && sc.layers.of[35] == -1 && sc.layers.of[0] == -1, "the scene takes the stage's layers");

	render(&sc, r, BUST_DEPTH_SORT, sorted);
	render(&sc, r, BUST_DEPTH_DANCERS, refined);
	render(&sc, r, BUST_DEPTH_BUFFER, buffered);
	int const ds = differ(sorted, buffered), dr = differ(refined, buffered);
	printf("  from above the right bin: %d pixels of the sort differ from the depth buffer's, %d of the refined picture's\n", ds, dr);
	CHECK(ds > 500, "the sort paints the bin's inside over its front (%d pixels)", ds);
	CHECK(dr * 4 < ds, "the refined depth keeps it under (%d pixels against %d)", dr, ds);

	int const count = sc.layers.count;
	sc.layers.count = 0;
	render(&sc, r, BUST_DEPTH_SORT, plain);
	CHECK(differ(plain, sorted) == 0, "the sort is the same with and without the layers");
	render(&sc, r, BUST_DEPTH_DANCERS, plain);
	CHECK(differ(plain, sorted) == 0, "without layers the refined stage is the sort's");
	sc.layers.count = count;

	bust_setup_free(&st);
	bust_battle_free(&b);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
