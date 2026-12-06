/* test_hud_art.c — the HUD's label sprites: the tables come from the EXE, the
 * sheet from DFS1/G_COMM_E.DFS (sub-entry 3, 256x256), and every rectangle
 * lies inside the page. */
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/hud_art.h"
#include "../src/app/settings.h"
#include "../src/script/content.h"
#include "../src/script/page.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	bust_exe exe;
	if (!as || !bust_exe_open(&exe, as)) {
		printf("no SCES_013.13; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 240);
	bust_hud_art a;
	bust_hud_art_load(&a, as, r);
	CHECK(bust_hud_art_ready(&a), "the sheet loads");
	bust_texture const *const t = bust_gfx_texture(r, a.tex);
	CHECK(t && t->w == 256 && t->h == 256 && t->clut_count >= 7, "the sheet is 256x256 (%d x %d)", t ? (int)t->w : 0, t ? (int)t->h : 0);
	CHECK(a.cd_label[0] + a.cd_label[2] <= 256 && a.cd_label[1] + 0x11 <= 256, "the countdown label fits");
	CHECK(a.rb_label[0] + a.rb_label[2] <= 256 && a.rb_label[1] + a.rb_label[3] <= 256, "the round label fits");
	CHECK(a.rb_label[2] > 0 && a.cd_label[2] > 0, "the labels have a width");
	for (int d = 0; d < 10; d++) {
		CHECK(a.cd_digit_u[d] + a.cd_digit_w[d] <= 256 && a.cd_digit_w[d] > 0, "countdown digit %d fits", d);
		CHECK(a.rb_digit_u[d] + a.rb_digit_w[d] <= 256 && a.rb_digit_w[d] > 0, "round digit %d fits", d);
	}
	CHECK(a.cd_digit_v + 0x11 <= 256 && a.rb_digit_v + 0x11 <= 256, "the digit rows fit");
	/* the port's banner letters, cut from the words: STAGE's five letters sum to its width less the four shared outlines.
	 * The Japanese sheet is other art, with no letters to cut: no word can be set, and Free Play's banner falls back to the
	 * stage's (bust_battle_intro_banner). */
	{
		int have = 0;
		for (int i = 0; i < 26; i++) {
			have += a.letter_w[i] > 0;
		}
		printf("banner letters: %d\n", have);
		int const sw = bust_hud_art_word_width(&a, "STAGE"), ss = bust_hud_art_word_width(&a, "SINGLE STAGE");
		if (have == 0) {
			CHECK(sw < 0 && ss < 0, "a sheet without letters sets no word (%d, %d)", sw, ss);
		} else {
			CHECK(sw == a.rb_label[2] - 1 || sw == a.rb_label[2], "STAGE rebuilt from its letters is as wide as the word (%d, %d)", sw,
				a.rb_label[2]);
			CHECK(ss > 0, "SINGLE STAGE can be set (%d)", ss);
		}
	}
	/* The combo popup draws pixels around (0x80, 0xb2) for combos 3 and 6, and nothing for 1: counted against the same
	 * frame with no combo (other HUD pieces reach that box on the 240-line editions). */
	static bust_battle_state bs;
	bs.rules = true;
	bs.intro[0] = 5;   /* in play: hud_frame runs (bust_battle_hud_on) */
	bs.ctx.beat_countdown = 5;
	static u32 no_combo[512 * 240];
	for (int combo = 0; combo <= 6; combo += combo == 0 ? 1 : combo == 1 ? 2 : 3) {
		bs.ctx.ps[0].combo = (s16)combo;
		bust_gfx_begin(r, 0);
		bust_hud_art_draw(&a, r, &bs, NULL);
		bust_gfx_end(r);
		u32 const *const px = bust_gfx_pixels(r);
		if (combo == 0) {
			memcpy(no_combo, px, sizeof no_combo); continue;
		}
		int lit = 0;
		for (int y = 0xb2 - 0x20; y < 0xb2 + 0x20; y++) {
			for (int x = 0x80 - 0x50; x < 0x80 + 0x50; x++) {
				if ((px[y * 512 + x] ^ no_combo[y * 512 + x]) & 0x00ffffff) {
					lit++;
				}
			}
		}
		if (combo == 1) {
			CHECK(lit == 0, "no popup for combo 1 (%d lit)", lit);
		} else {
			CHECK(lit > 100, "combo %d draws the popup (%d lit)", combo, lit);
		}
	}
	/* after the stream's end (the song-end phase, before the result's banners) hud_frame does not run: the frame drawn with
	 * the HUD equals the same frame drawn without it */
	bs.phase = BUST_PHASE_SONG_END;
	bs.ctx.ps[0].combo = 6;
	{
		static u32 base[512 * 240];
		int diff = 0;
		for (int pass = 0; pass < 2; pass++) {
			bust_gfx_begin(r, 0);
			if (pass) {
				bust_hud_art_draw(&a, r, &bs, NULL);
			}
			bust_gfx_end(r);
			u32 const *const px = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 240; i++) {
				if (pass) {
					diff += px[i] != base[i];
				} else {
					base[i] = px[i];
				}
			}
		}
		CHECK(diff == 0, "no HUD after the stream's end (%d pixels differ)", diff);
	}
	bs.phase = BUST_PHASE_PLAY;
	/* The finale's flash at the centre. */
	memset(&bs, 0, sizeof(bs));
	bs.rules = true;
	bs.phase = BUST_PHASE_RESULT;
	bs.fin_state = 2;
	bust_gfx_begin(r, 0);
	bust_hud_art_draw(&a, r, &bs, NULL);
	bust_gfx_end(r);
	{
		u32 const *const px = bust_gfx_pixels(r);
		int lit = 0;
		for (int y = 0x80 - 0x20; y < 0x80 + 0x20; y++) {
			for (int x = 0x100 - 0x70; x < 0x100 + 0x70; x++) {
				if (px[y * 512 + x] & 0x00ffffff) {
					lit++;
				}
			}
		}
		CHECK(lit > 200, "the finale's flash draws (%d lit)", lit);
	}
	/* The effects' palettes: the orbit and the rising puffs take entry 1 of the effect table (0x8005904c + 0x44, fx_orbit_update
	 * 0x8001ae0c), the bursts entry 3 (+ 0xa4). The art set's palettes lie in VRAM where the frozen RAM's CLUT words point. */
	{
		char archive[64];
		u32 e[4];
		CHECK(bust_art_entries("hud_page", archive, sizeof archive, e, 4) == 4, "hud_page lists the page and three palettes");
		bust_archive *par = bust_assets_archive(as, archive);
		bust_test_ram ram;
		bool const have_ram = bust_test_ram_load(&ram);
		static u32 const word_at[2] = { 0x800590f0, 0x80059090 };   /* entry 3's CLUT (the prompts, the bursts), entry 1's (the orbit) */
		static int const sub[2] = { 1, 3 };
		for (int k = 0; k < 2 && par; k++) {
			size_t n = 0;
			u8 const *tim = bust_archive_raw(par, e[sub[k]], &n);
			CHECK(tim && n >= 20 && rd32(tim) == 0x10 && (rd32(tim + 4) & 8) && rd16(tim + 16) == 16 && rd16(tim + 18) == 16,
				"palette %d is a TIM of 16 rows of 16", k);
			if (!tim || n < 20) {
				continue;
			}
			u16 const word = (u16)((rd16(tim + 14) << 6) | (rd16(tim + 12) >> 4));
			if (have_ram) {
				CHECK(bust_test_ram_u16(&ram, word_at[k]) == word, "palette %d is the effect table's CLUT (%04x, the RAM's %04x)", k, word,
					bust_test_ram_u16(&ram, word_at[k]));
			}
		}
		bust_texture const *const fx = bust_gfx_texture(r, a.tex_fx), *const btn = bust_gfx_texture(r, a.tex_btn);
		CHECK(fx && btn && a.tex_fx != a.tex_btn, "the effects' page has its own palette");
		if (fx && btn) {
			CHECK(memcmp(fx->clut + 6 * 256, btn->clut + 6 * 256, 16 * sizeof fx->clut[0]) != 0, "row 6 of the two palettes differs");
		}
	}
	/* ATTACK BUTTON: on a real battle in a free section with stock, the setting adds pixels beside player 1's icons; with the
	 * stock spent (not ready) it adds them darker. Each frame against the same state drawn with the setting off. */
	if (bust_content_ensure_default(as)) {
		static bust_battle_state rb;
		bust_battle_start(&rb, as, 7, 2, 1, 2);
		int t = 0;
		while (t < 6000 && !(bust_battle_hud_on(&rb) && bust_battle_attack_ready(&rb, 0))) {
			bust_battle_set_pad(&rb, 0); bust_battle_tick(&rb); t++;
		}
		CHECK(t < 6000, "a battle comes to a free section with an attack ready");
		bust_settings *const st = bust_settings_create();
		static u32 base[512 * 240];
		int n[2] = { 0, 0 };
		u64 sum[2] = { 0, 0 };
		for (int spent = 0; spent < 2; spent++) {
			rb.ctx.ps[0].energy = spent ? 0 : 1;
			for (int on = 0; on < 2; on++) {
				bust_settings_set_attack_button(st, on);
				bust_gfx_begin(r, 0);
				bust_hud_art_draw(&a, r, &rb, st);
				bust_gfx_end(r);
				u32 const *const px = bust_gfx_pixels(r);
				for (int i = 0; i < 512 * 240; i++) {
					if (!on) {
						base[i] = px[i];
					} else if (px[i] != base[i]) {
						n[spent]++;
						sum[spent] += (px[i] & 0xff) + ((px[i] >> 8) & 0xff) + ((px[i] >> 16) & 0xff);
					}
				}
			}
		}
		CHECK(n[0] > 20 && n[1] > 20, "the button draws, ready and not (%d, %d pixels)", n[0], n[1]);
		CHECK(n[0] > 0 && n[1] > 0 && sum[0] / (u64)n[0] > sum[1] / (u64)n[1], "not ready, it is darker (%llu, %llu)", (unsigned long long)(n[0] ? sum[0] / (u64)n[0] : 0),
			(unsigned long long)(n[1] ? sum[1] / (u64)n[1] : 0));
		bust_settings_destroy(st);
		bust_battle_free(&rb);
	}
	bust_hud_art_free(&a, r);
	bust_gfx_destroy(r);
	bust_assets_close(as);
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
