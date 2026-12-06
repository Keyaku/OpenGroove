/* test_hiro_screen.c — HIRO's video screen (scripts/stages/video_screen.lua with HIRO's parameters; ST_HIRO f_801e2464) and
 * the renderer's last-frame texture it draws mode 0 with. */
#include <stdio.h>
#include <string.h>

#include "../src/app/battle_setup.h"
#include "../src/gfx/gfx.h"
#include "../src/script/stage_script.h"
#include "stage_script_util.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The script's state in T.self from a seed; runs it to tick `end` (2 a frame) from `t`. */
static void fresh(u32 const seed)
{
	char src[200];
	snprintf(src, sizeof src, "local s = T.self s.rng = bust.math.rng(%u) s.mode, s.pic_x, s.colour, s.cell = 0, 0, 0, {} "
		"for k = 0, 14 do s.cell[k] = 0 end return 0", seed);
	stage_script_do(src, 0);
}

static void run_to(u32 *t, u32 const end, int const ids[2])
{
	char src[200];
	snprintf(src, sizeof src, "for t = %u + 2, %u, 2 do T.M.step(T.self, t, 2, { %d, %d }) end return 0", *t, end, ids[0], ids[1]);
	stage_script_do(src, 0);
	*t = end;
}

static int cell(int k) { char src[60]; snprintf(src, sizeof src, "return T.self.cell[%d]", k); return (int)stage_script_do(src, -1); }
static int mode(void) { return (int)stage_script_do("return T.self.mode", -1); }
static int colour_of(int const id) { char src[80]; snprintf(src, sizeof src, "return T.M.colour_of(T.self, %d)", id); return (int)stage_script_do(src, -1); }

/* The HIRO stage's frame with every cell set to `v` (0xff: no cell drawn) and the screen's records shown, lit pixels
 * counted. */
static int render_cells(bust_renderer *const r, bust_scene *const sc, bust_battle_setup *const st, bust_battle_state const *const b, int index, int const v)
{
	char src[256];
	snprintf(src, sizeof src, "(function() for k = 0, 14 do self.cell[k] = %d end self.mode = 1 "
		"package.loaded['stages.video_screen'].show_screen(self, { tick = 0 }) return 0 end)()", v);
	bust_stage_script_eval(index, src, 0);
	bust_setup_pose_dancers(st, b);
	bust_gfx_begin(r, 0);
	bust_scene_render(sc, r);
	bust_gfx_end(r);
	u32 const *const px = bust_gfx_pixels(r);
	int n = 0;
	for (int i = 0; i < 512 * 240; i++) {
		n += (px[i] & 0xffffff) != 0;
	}
	return n;
}

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HIRO", "stages.video_screen")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	printf("test: HIRO's screen\n");
	fresh(9);
	int ids[2] = { 2, 8 };   /* FRIE against HIRO */
	u32 t = 0;
	run_to(&t, 0x1fe, ids);
	CHECK(mode() == 0, "mode 0 until bit 9 first flips (%d)", mode());
	run_to(&t, 0x200, ids);
	CHECK(mode() == 1, "(0x200 >> 9) %% 3 = 1: mode 1 (%d)", mode());
	/* bit 6 flips with bit 9: the checkerboard is toggled in the frame that sets it, the middle row's 1..3 kept */
	CHECK(cell(0) == 1 && cell(1) == 0 && cell(5) == 0 && cell(6) == 0 && cell(7) == 1, "the checkerboard");
	run_to(&t, 0x240, ids);
	CHECK(cell(0) == 0 && cell(1) == 1 && cell(6) == 0 && cell(7) == 1, "toggled at 0x240");
	run_to(&t, 0x400, ids);
	CHECK(mode() == 2 || mode() == 3, "(0x400 >> 9) %% 3 = 2: mode 2 or 3 (%d)", mode());
	int const col = (int)stage_script_do("return T.self.colour", -1);
	if (mode() == 3) {
		CHECK(col == colour_of(2) || col == colour_of(8), "a present dancer's colour (%d)", col);
	} else {
		CHECK(cell(6) == 0 && cell(7) == 0 && cell(8) == 0 && cell(0) == 2, "mode 2's cells, toggled in the same frame");
	}
	run_to(&t, 0x600, ids);
	int const pic = (int)stage_script_do("return T.self.pic_x", -1);
	CHECK(mode() == 0 && (pic == 0 || pic == 0x100), "(0x600 >> 9) %% 3 = 0: the feed (%d, x %d)", mode(), pic);
	/* practice: the only present dancer's colour */
	int solo[2] = { -1, 4 };
	int threes = 0;
	for (int k = 0; k < 40; k++) {
		fresh(100 + (u32)k);
		u32 tt = 0x3fe;
		run_to(&tt, 0x400, solo);
		if (mode() == 3) {
			threes++; CHECK(stage_script_do("return T.self.colour", -1) == colour_of(4), "the solo dancer's colour");
		}
	}
	CHECK(threes > 15 && threes < 40, "mode 3 three times in four (%d of 40)", threes);

	/* The last-frame texture: a frame filled red, then a poly on BUST_GFX_FRAME_TEXTURE copies it. */
	bust_renderer *const r = bust_gfx_create(512, 240);
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.nverts = 4; q.double_sided = true; q.texture = BUST_GFX_FRAME_TEXTURE;
	q.x[0] = q.x[3] = 10; q.x[1] = q.x[2] = 60; q.y[0] = q.y[1] = 10; q.y[2] = q.y[3] = 60;
	q.u[0] = q.u[3] = 300; q.u[1] = q.u[2] = 350; q.v[0] = q.v[1] = 100; q.v[2] = q.v[3] = 150;
	for (int k = 0; k < 4; k++) {
		q.r[k] = q.g[k] = q.b[k] = 0x80;
	}
	bust_gfx_begin(r, 0x00ff0000u);
	bust_gfx_submit(r, &q);   /* asks for the frame: the next begin keeps this one */
	bust_gfx_end(r);
	bust_gfx_begin(r, 0x000000ffu);
	bust_gfx_submit(r, &q);
	bust_gfx_end(r);
	u32 const *const px = bust_gfx_pixels(r);
	CHECK((px[30 * 512 + 30] & 0xffffff) == 0xff0000u, "the poly shows the last frame (%06x)", px[30 * 512 + 30] & 0xffffff);
	CHECK((px[100 * 512 + 200] & 0xffffff) == 0x0000ffu, "the rest is this frame's clear");
	bust_gfx_destroy(r);

	/* On the disc's HIRO stage: the cells cover pixels the stage leaves dark (no cell vs TIM 4's pictures vs black). */
	if (argc > 1 && argv[1][0]) {
		bust_assets *const a = bust_assets_open(argv[1]);
		bust_renderer *const rr = bust_gfx_create(512, 240);
		static bust_scene sc;
		bust_scene_init(&sc);
		static bust_battle_state b;
		bust_battle_start(&b, a, 7, 2, 1, 8);
		static bust_battle_setup st;
		bust_setup_init(&st, a, rr, &sc);
		int index = -1;
		bust_stage_def const *const sd = bust_content_stage(8);
		for (int k = 0; sd && k < sd->script_count; k++) {
			if (!strcmp(sd->scripts[k], "stages.video_screen")) {
				index = k;
			}
		}
		if (a && bust_setup_load_round(&st, &b) && index >= 0 && bust_stage_script_eval(index, "self.on", 0)) {
			bust_setup_step_camera(&st, 600);
			int const none = render_cells(rr, &sc, &st, &b, index, 0xff), pic_cells = render_cells(rr, &sc, &st, &b, index, 3 + 5);
			printf("  lit pixels: no cells %d, pictures %d\n", none, pic_cells);
			CHECK(pic_cells != none, "the cells draw on the HIRO stage (%d vs %d)", pic_cells, none);
		} else {
			printf("  no HIRO stage; the stage check skipped\n");
		}
		bust_setup_free(&st);
		bust_gfx_destroy(rr);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
