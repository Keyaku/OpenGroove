/* test_kery_swap.c — KERY's TIM swap (scripts/stages/light_spin.lua with KERY's parameters, read from the overlay) against
 * the overlay's frame function 0x801e2298 and its copy f_801e182c, in a round on the disc: from tier 2 the spin's rate
 * climbs one a frame, and once it reaches 0x80 TIM 3's image (its first 0x40 x 0xc0 halfwords and the 0x20 x 0x40 below)
 * and CLUT rows 0..13 are TIM 1's; before that, TIM 2's. */
#include <string.h>

#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

/* whether TIM `a`'s live texture holds TIM `b`'s file pixels in the swapped rects and its CLUT rows 0..13 */
static bool holds(bust_battle_setup *const st, bust_renderer *const r, int const a, int const b)
{
	bust_texture src;
	if (!bust_archive_texture(st->stage.archive, st->stage.tims[b].res_index, &src) || !src.index) {
		return false;
	}
	bust_texture const *t = bust_gfx_texture(r, st->stage.tim_texture[a]);
	int const k = st->stage.tims[a].px_per_hw;
	bool same = t && t->index && k > 0;
	for (int y = 0; y < 0x100; y++) {
		if (!same) {
			break;
		}
		int const w = (y < 0xc0 ? 0x40 : 0x20) * k;
		same = (u32)w <= t->w && (u32)w <= src.w && !memcmp(t->index + (size_t)y * t->w, src.index + (size_t)y * src.w, (size_t)w);
	}
	for (int row = 0; row < 14; row++) {
		if (!same) {
			break;
		}
		same = !memcmp(t->clut + (size_t)row * 256, src.clut + (size_t)row * 256, 16 * 2);
	}
	bust_texture_free(&src);
	return same;
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = argc > 1 ? bust_assets_open(argv[1]) : NULL;
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const rr = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, bust_chart_stage_of("KERY"));
	static bust_battle_setup st;
	bust_setup_init(&st, a, rr, &sc);
	if (!bust_setup_load_round(&st, &b)) {
		printf("FAIL: no KERY round\n"); return 1;
	}
	printf("test: TIMs 1, 2 and 3 at one depth (%d %d %d pixels a halfword)\n", st.stage.tims[1].px_per_hw, st.stage.tims[2].px_per_hw, st.stage.tims[3].px_per_hw);
	CHECK(st.stage.tims[1].px_per_hw && st.stage.tims[1].px_per_hw == st.stage.tims[2].px_per_hw && st.stage.tims[1].px_per_hw == st.stage.tims[3].px_per_hw, "one depth");
	u32 t = 0;
	for (int f = 0; f < 40; f++, t += 2) {
		b.clock.tick = t; bust_stage_behaviours_tick(&st, &b, rr, 0); b.clock.tick = t + 1; bust_stage_behaviours_tick(&st, &b, rr, 0);
	}
	printf("test: at tier 0, TIM 2's\n");
	CHECK(holds(&st, rr, 1, 2), "TIM 1 holds TIM 2's rects and rows at tier 0");
	int at = -1;
	for (int f = 0; f < 200; f++, t += 2) {
		if (at >= 0) {
			break;
		}
		b.clock.tick = t; bust_stage_behaviours_tick(&st, &b, rr, 2); b.clock.tick = t + 1; bust_stage_behaviours_tick(&st, &b, rr, 2);
		if (holds(&st, rr, 1, 3)) {
			at = f;
		}
	}
	printf("test: from tier 2, TIM 3's after the rate reaches 0x80 (frame %d of tier 2)\n", at);
	CHECK(at >= 0x7e && at <= 0x80, "the swap after 0x80 frames of tier 2 (frame %d)", at);
	for (int f = 0; f < 60; f++, t += 2) {
		b.clock.tick = t; bust_stage_behaviours_tick(&st, &b, rr, 0); b.clock.tick = t + 1; bust_stage_behaviours_tick(&st, &b, rr, 0);
	}
	CHECK(holds(&st, rr, 1, 3), "TIM 3's stays when the tier falls back");
	bust_setup_free(&st);
	bust_scene_free(&sc);
	bust_gfx_destroy(rr);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
