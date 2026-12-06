/* test_hud_word.c — the battle HUD's words and the credits without the disc's fonts: the open pixel font at their cells. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/font_text.h"
#include "../src/app/frontend_draw.h"
#include "../src/app/hud.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	bust_font_text_set_dir("build/fonts");
	if (!bust_font_text_available(BUST_TF_PIXEL)) {
		printf("no build/fonts (offline build); skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_hud_set_font(NULL);   /* no disc */
	bust_gfx_begin(r, 0);
	bust_gfx_set_group(r, BUST_GROUP_HUD);
	bust_hud_word(r, 100, 40, "SCORE", 0xffffffu);
	bust_gfx_end(r);
	bust_gfx_measure m;
	bool const drawn = bust_gfx_measured(r, BUST_GROUP_HUD, &m);
	CHECK(drawn && m.count == 4, "one quad of the open font (%d corners)", drawn ? m.count : 0);
	f32 const w = m.x1 - m.x0, h = m.y1 - m.y0;
	CHECK(drawn && w >= 30.0f - 1.0f && w <= 30.0f + 8.0f, "about 6 units a letter: %.1f for 5 letters (with the outline's pad)", w);
	CHECK(drawn && h >= 6.0f && h <= 14.0f, "the cell's height (%.1f)", h);
	CHECK(drawn && m.x0 <= 100.0f && m.y0 <= 40.0f, "at its place (%.1f, %.1f)", m.x0, m.y0);
	/* the credits without the disc's credit font: the same face, one quad at the 10-unit pen */
	bust_fe_art art;
	memset(&art, 0, sizeof art);
	bust_gfx_begin(r, 0);
	bust_gfx_set_group(r, BUST_GROUP_HUD);
	bust_fe_draw_credit_text(&art, r, 50, 100.0f, "THANKS");
	bust_gfx_end(r);
	bool const cd = bust_gfx_measured(r, BUST_GROUP_HUD, &m);
	CHECK(cd && m.count == 4 && m.x1 - m.x0 >= 60.0f - 1.0f && m.x1 - m.x0 <= 60.0f + 10.0f, "the credits' line in the open font, 10 a letter (%.1f)",
		cd ? m.x1 - m.x0 : 0.0f);
	/* in the flat layer (gfx.h) the word is rasterised at the layer's pixels: four times the lines, at the same place */
	{
		f32 const w1 = w, h1 = h, x1 = m.x0;
		(void)x1;
		bust_gfx_set_flat_layer(r, 2048, 1024);
		u32 tex_frame = 0, tex_layer = 0;
		for (int pass = 0; pass < 2; pass++) {
			bust_gfx_begin(r, 0);
			if (pass) {
				bust_gfx_flat_begin(r);
			}
			bust_gfx_set_group(r, BUST_GROUP_HUD);
			bust_hud_word(r, 100, 40, "LEVEL", 0xffffffu);
			bust_gfx_end(r);
			bool const ok = bust_gfx_measured(r, BUST_GROUP_HUD, &m);
			if (pass) {
				CHECK(ok && fabsf((m.x1 - m.x0) - w1) <= 4.0f && fabsf((m.y1 - m.y0) - h1) <= 4.0f, "in the layer the word keeps its size, less the margins' part of a unit (%.1f x %.1f against %.1f x %.1f)",
					m.x1 - m.x0, m.y1 - m.y0, w1, h1);
			}
			u32 last = 0;
			for (u32 id = 1; id < 64; id++) {
				if (bust_gfx_texture(r, id)) {
					last = id;
				}
			}
			if (pass) {
				tex_layer = last;
			} else {
				tex_frame = last;
			}
		}
		bust_texture const *const tf = bust_gfx_texture(r, tex_frame), *const tl = bust_gfx_texture(r, tex_layer);
		CHECK(tf && tl && tex_layer != tex_frame && tl->h >= tf->h * 3 && tl->w >= tf->w * 3, "the layer's text has four times the pixels (%u x %u against %u x %u)",
			tl ? tl->w : 0, tl ? tl->h : 0, tf ? tf->w : 0, tf ? tf->h : 0);
		int lit = 0;
		for (u32 i = 0; tl && i < tl->w * tl->h; i++) {
			lit += tl->rgba[i * 4 + 3] != 0 && tl->rgba[i * 4] == 0xff;
		}
		CHECK(lit > 16 * 40, "and its letters are drawn (%d inked pixels)", lit);
	}
	bust_gfx_destroy(r);
	printf(failures ? "FAILURES\n" : "OK\n");
	return failures != 0;
}
