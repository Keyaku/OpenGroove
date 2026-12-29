/* hud_art.c — the HUD's label sprites from the common sheet. */
#include "hud_art.h"

#include <string.h>

#include "../format/lang.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "hud.h"
#include "scene.h"
#include "settings.h"

#include "template.h"
#include "upload.h"


/* kyotu00's page (sub-entry 1) with the CLUT of a palette-only TIM (sub-entry `pal_sub`). */
static u32 page_with_palette(bust_archive *ar, bust_renderer *r, u32 page, u32 pal_sub);

/* The art set's hud_page (scripts/assets/art/intl.bdat): kyotu00's page, then the palettes of kyotu12, kyotu13 and kyotu10
 * (a set without the fourth, a mod's older one, draws those effects with kyotu12's: e[3] = e[1]). */
static bust_archive *hud_page(bust_assets *const assets, u32 e[4])
{
	char archive[64];
	int const n = bust_art_entries("hud_page", archive, sizeof archive, e, 4);
	if (n == 3) {
		e[3] = e[1];
	}
	return n >= 3 ? bust_assets_archive(assets, archive) : NULL;
}

u32 bust_hud_art_icon_page(bust_assets *const assets, bust_renderer *const r)
{
	u32 e[4];
	bust_archive *ar = hud_page(assets, e);
	return ar ? page_with_palette(ar, r, e[0], e[1]) : 0;
}

u32 bust_hud_art_fx_page(bust_assets *const assets, bust_renderer *const r)
{
	u32 e[4];
	bust_archive *ar = hud_page(assets, e);
	return ar ? page_with_palette(ar, r, e[0], e[3]) : 0;
}

static u32 page_with_palette(bust_archive *ar, bust_renderer *const r, u32 const page, u32 pal_sub)
{
	bust_texture b;
	size_t pal_size = 0;
	u8 const *pal = bust_archive_raw(ar, pal_sub, &pal_size);
	if (!bust_archive_texture(ar, page, &b)) {
		return 0;
	}
	if (pal && pal_size >= 0x18 && rd32(pal) == 0x10 && (rd32(pal + 4) & 8)) {
		u32 const w = rd16(pal + 16), h = rd16(pal + 18);
		if (w == 16 && h <= b.clut_count && 20 + (size_t)w * h * 2 <= pal_size) {
			for (u32 row = 0; row < h; row++) {
				for (u32 i = 0; i < w; i++) {
					b.clut[row * 256 + i] = rd16(pal + 20 + ((size_t)row * w + i) * 2);
				}
			}
		}
	}
	return bust_gfx_upload_texture(r, &b);
}

/* The letters of a word drawn on the sheet: each letter's fill is a run of columns holding the fill index (the word's most
 * used one; the outline and its two shading steps are the others), and neighbouring letters share a 2-column outline; a letter is its fill with the two outline columns on each side. A space (transparent
 * columns) and a punctuation mark in `word` are skipped; nothing is kept unless the fills and the letters agree. */
static void cut_letters(bust_hud_art *const a, bust_texture const *const t, int u, int const v, int const w, int const h, char const *const word)
{
	if (!t->index || u + w > (int)t->w || v + h > (int)t->h) {
		return;
	}
	int count[256] = { 0 }, fillc = 0;
	for (int y = v; y < v + h; y++) {
		for (int x = u; x < u + w; x++) {
			count[t->index[(size_t)y * t->w + (size_t)x]]++;
		}
	}
	for (int i = 1; i < 256; i++) {
		if (count[i] > count[fillc] || !fillc) {
			fillc = count[i] ? i : fillc;
		}
	}
	if (!fillc) {
		return;
	}
	int start[16], end[16], n = 0;
	bool in = false;
	for (int x = u; x <= u + w; x++) {
		if (n >= 16) {
			break;
		}
		bool fill = false;
		for (int y = v; x < u + w && y < v + h; y++) {
			if (t->index[(size_t)y * t->w + (size_t)x] == fillc) {
				fill = true; break;
			}
		}
		if (fill && !in) {
			start[n] = x; in = true;
		}
		if (!fill && in) {
			end[n++] = x; in = false;
		}
	}
	char letters[16];
	int m = 0;
	for (char const *c = word; *c; c++) {
		if (m >= 16) {
			break;
		}
		if (*c >= 'A' && *c <= 'Z') {
			letters[m++] = *c;
		}
	}
	int marks = 0;
	for (char const *c = word; *c; c++) {
		marks += *c == '!' || *c == '?';
	}
	if (n != m + marks) {
		return;   /* the punctuation marks come last in these words */
	}
	for (int k = 0; k < m; k++) {
		int i = letters[k] - 'A';
		if (a->letter_w[i]) {
			continue;
		}
		int const x0 = start[k] - 2 < u ? u : start[k] - 2, x1 = end[k] + 2 > u + w ? u + w : end[k] + 2;
		a->letter_u[i] = (u8)x0; a->letter_v[i] = (u8)v; a->letter_w[i] = (u8)(x1 - x0);
	}
}

int bust_hud_art_word_width(bust_hud_art const *const a, char const *const text)
{
	int x = 0, last = 0;
	for (char const *c = text; *c; c++) {
		if (*c == ' ') {
			x += 0xc; last = 0; continue;
		}
		if (*c < 'A' || *c > 'Z' || !a->letter_w[*c - 'A']) {
			return -1;
		}
		x += a->letter_w[*c - 'A'] - (last ? 2 : 0);   /* the shared outline */
		last = 1;
	}
	return x;
}

/* `text` in the banner letters, top-left at (x, y), 17 rows */
static void hud_word(bust_hud_art const *a, bust_renderer *r, char const *text, int x, int y);

/* The Japanese EXE's own address (not translated as PAL's: the KSEG1 mirror, game/region.h) and the low byte of the
 * instruction there: its immediate. */
static u32 ja_native(u32 const a) { return 0xa0000000u | (a & 0x1fffffffu); }
static u8 ja_imm(bust_exe const *const e, u32 const a) { return (u8)(bust_exe_u32(e, ja_native(a)) & 0xffu); }

void bust_hud_art_load(bust_hud_art *const a, bust_assets *const assets, bust_renderer *const r)
{
	memset(a, 0, sizeof(*a));
	bust_exe exe;
	if (!bust_exe_open(&exe, assets)) {
		return;
	}
	u32 sheet_e, pe[4];
	bust_archive *const ar = bust_art_archive(assets, "hud_sheet", 0, &sheet_e);   /* kyotu20 */
	bust_archive *const par = hud_page(assets, pe);
	bust_texture t;
	if (!ar || !bust_archive_texture(ar, sheet_e, &t)) {
		return;
	}
	bust_texture sheet = t;   /* its index plane, read below before the upload takes it */
	sheet.index = NULL;
	if (t.index) {
		sheet.index = bust_alloc((size_t)t.w * t.h);
		if (sheet.index) {
			memcpy(sheet.index, t.index, (size_t)t.w * t.h);
		}
	}
	a->tex = bust_gfx_upload_texture(r, &t);
	bust_gfx_lettering(r, a->tex);   /* the banners, the reactions' words, the plates */
	a->tex_btn = par ? page_with_palette(par, r, pe[0], pe[1]) : 0;   /* kyotu12 (VRAM (992,64)) */
	a->tex_fx = par ? page_with_palette(par, r, pe[0], pe[3]) : 0;   /* kyotu10 (VRAM (976,64)) */
	a->tex_lvl = par ? page_with_palette(par, r, pe[0], pe[2]) : 0;   /* kyotu13 (VRAM (1008,71)) */
	a->tex_no_pad = bust_upload_art(r, assets, "no_pad", 0, &a->no_pad_w, &a->no_pad_h);   /* the pause's no-pad picture, with its own palette */
	for (int id = 0; id < bust_roster_count(); id++) {
		char path[64];
		bust_texture nt;
		u8 nb[5];
		for (int k = 0; k < 5; k++) {
			nb[k] = bust_exe_u8(&exe, 0x80054ed8u + (u32)(id * 5 + k));
		}
		if (!bust_roster_path(path, sizeof path, id, 0, 0, true)) {
			continue;
		}
		bust_archive *const tr = bust_assets_archive(assets, path);
		if (!tr || !nb[2] || !bust_archive_texture(tr, 3u + nb[2], &nt)) {
			continue;
		}
		if (nb[0] + nb[4] > (int)nt.w || nb[1] + 0x11 > (int)nt.h || nb[3] >= nt.clut_count) {
			continue;
		}
		a->name_u[id] = nb[0]; a->name_v[id] = nb[1]; a->name_row[id] = nb[3];
		a->name_w[id] = nb[4];
		/* the name alone, of a sheet of 256 x 256 that holds the face's parts too: its rectangle and, for the scaler to
		 * read, a few texels around it */
		enum { AROUND = 4 };
		int const words = bust_lay_i("hud_art.words", 2), high = words > 0x11 ? words : 0x11;
		int const x0 = nb[0] > AROUND ? nb[0] - AROUND : 0, y0 = nb[1] > AROUND ? nb[1] - AROUND : 0;
		int const right = nb[0] + nb[4] + AROUND, low = nb[1] + high + AROUND;
		int const x1 = right < (int)nt.w ? right : (int)nt.w, y1 = low < (int)nt.h ? low : (int)nt.h;
		if (bust_texture_crop(&nt, (u32)x0, (u32)y0, (u32)(x1 - x0), (u32)(y1 - y0))) {
			a->name_u[id] = (u8)(nb[0] - x0);
			a->name_v[id] = (u8)(nb[1] - y0);
		}
		a->name_tex[id] = bust_gfx_upload_texture(r, &nt);
		bust_gfx_lettering(r, a->name_tex[id]);
	}
	/* each table read into a copy of its own, then put in place whole: byte by byte, a link-time optimised build (the
	 * PSP's) loses the bounds of the fields and warns of a write past them */
	s8 stock[sizeof a->stock_frame];
	for (int i = 0; i < BUST_ARRAY_LEN(stock); i++) {
		stock[i] = bust_exe_s8(&exe, 0x80054d94u + (u32)i);
	}
	memcpy(a->stock_frame, stock, sizeof stock);
	u8 glyph[sizeof a->combo_glyph];
	for (int i = 0; i < BUST_ARRAY_LEN(glyph); i++) {
		glyph[i] = bust_exe_u8(&exe, 0x80054e04u + (u32)i);
	}
	memcpy(a->combo_glyph, glyph, sizeof glyph);
	if (bust_art_ja()) {
		/* The Japanese banners keep their rectangles as immediates in each function, not in per-language tables (one
		 * language, other art: .claude/docs/decomp/japan.md "The HUD"): {u, v, w, h} read at those instructions; u is the sheet's
		 * base (0) where the function adds none; the digits' u from the table at 0x8005124c, their width an immediate. */
		struct { u8 *f; u32 at[4]; } const B[] = {
			{ a->b_draw, { 0x800244f8u, 0x800244fcu, 0x8002453cu, 0x80024544u } },     /* hud_banner_result */
			{ a->b_over, { 0, 0x80024644u, 0x80024684u, 0x8002468cu } },               /* hud_banner_a */
			{ a->b_lose, { 0, 0x8002478cu, 0x800247ccu, 0x800247d4u } },               /* hud_banner_b */
			{ a->b_ready, { 0, 0x800248d4u, 0x80024914u, 0x8002491cu } },              /* hud_banner_c */
			{ a->b_go, { 0, 0x80024a1cu, 0x80024a5cu, 0x80024a64u } },                 /* hud_banner_d */
			{ a->b_wins, { 0, 0x80024ff4u, 0x80025028u, 0x80025048u } },               /* hud_name_banner's second sprite */
			{ a->cd_label, { 0, 0x80024b88u, 0x80024be4u, 0x80024bf0u } },             /* hud_countdown's label */
			{ a->rb_label, { 0, 0x800251bcu, 0x80025218u, 0x80025224u } },             /* hud_round_banner's STAGE */
		};
		for (size_t n = 0; n < sizeof B / sizeof B[0]; n++) {
			for (int k = 0; k < 4; k++) {
				B[n].f[k] = B[n].at[k] ? ja_imm(&exe, B[n].at[k]) : 0;
			}
		}
		a->cd_digit_v = ja_imm(&exe, 0x80024cb8u);
		a->rb_digit_v = ja_imm(&exe, 0x800252d0u);
		for (int d = 0; d < 10; d++) {
			a->cd_digit_u[d] = a->rb_digit_u[d] = bust_exe_u8(&exe, ja_native(0x8005124cu + (u32)d));
			/* hud_countdown's digit (0x80024cbc): 0x1e wide, the 1 0x14 (0x80024cc4 / 0x80024cc8) */
			a->cd_digit_w[d] = d == 1 ? ja_imm(&exe, 0x80024cc8u) : ja_imm(&exe, 0x80024cc4u);
			/* hud_round_banner's single digit (0x8002540c..0x80025424): 0x1e wide, the 1 0x14, as the countdown's; 8 and 9 a
			 * row lower (one width, 0x14, for every digit; the real second round's STAGE at x 172,
			 * centred on 0xa8) */
			a->rb_digit_w[d] = d == 1 ? ja_imm(&exe, 0x80025424u) : ja_imm(&exe, 0x80025420u);
		}
		/* its row: 8 and 9 one row down (0x80024cb8, the low byte 0xd6), the others on the stage digits' row (the real
		 * countdown's packets: 0, 2, 4, 6 at v 197, 8 at 214) */
		a->cd_digit_v_low = a->rb_digit_v;
	} else {
		int const lang = bust_lang();
		for (int k = 0; k < 4; k++) {
			a->b_draw[k] = bust_exe_u8(&exe, 0x80054e30u + (u32)(k * 8) + lang);   /* u, v, w, h at 0x80054e30/38/40/48 */
			a->b_wins[k] = bust_exe_u8(&exe, 0x80054f20u + (u32)(k * 8) + lang);
		}
		a->b_over[0] = 0; a->b_over[1] = 0x92; a->b_over[2] = bust_exe_u8(&exe, 0x80054e50u + lang); a->b_over[3] = 0x11;
		a->b_lose[0] = bust_exe_u8(&exe, 0x80054e58u + lang); a->b_lose[1] = bust_exe_u8(&exe, 0x80054e60u + lang);
		a->b_lose[2] = bust_exe_u8(&exe, 0x80054e68u + lang); a->b_lose[3] = 0x11;
		a->b_ready[0] = 0; a->b_ready[1] = bust_exe_u8(&exe, 0x80054e70u + lang);
		a->b_ready[2] = bust_exe_u8(&exe, 0x80054e78u + lang); a->b_ready[3] = bust_exe_u8(&exe, 0x80054e80u + lang);
		a->b_go[0] = bust_exe_u8(&exe, 0x80054e88u + lang); a->b_go[1] = bust_exe_u8(&exe, 0x80054e90u + lang);
		a->b_go[2] = bust_exe_u8(&exe, 0x80054e98u + lang); a->b_go[3] = 0x11;
		a->cd_label[0] = bust_exe_u8(&exe, 0x80054ea0u + lang);
		a->cd_label[1] = bust_exe_u8(&exe, 0x80054ea8u + lang);
		a->cd_label[2] = bust_exe_u8(&exe, 0x80054eb0u + lang);
		a->cd_digit_v = bust_exe_u8(&exe, 0x80054eb8u + lang);
		a->rb_label[0] = bust_exe_u8(&exe, 0x80054f40u + lang);
		a->rb_label[1] = bust_exe_u8(&exe, 0x80054f48u + lang);
		a->rb_label[2] = bust_exe_u8(&exe, 0x80054f50u + lang);
		a->rb_label[3] = bust_exe_u8(&exe, 0x80054f58u + lang);
		a->rb_digit_v = bust_exe_u8(&exe, 0x80054f60u + lang);
		for (int d = 0; d < 10; d++) {
			a->cd_digit_u[d] = bust_exe_u8(&exe, 0x80054ec0u + (u32)d);
			a->cd_digit_w[d] = bust_exe_u8(&exe, 0x80054eccu + (u32)d);
			a->rb_digit_u[d] = bust_exe_u8(&exe, 0x80054f68u + (u32)d);
			a->rb_digit_w[d] = bust_exe_u8(&exe, 0x80054f74u + (u32)d);
		}
	}
	if (sheet.index && !bust_art_ja()) {   /* the Japanese sheet is other art: no English letters to cut */
		/* GAME OVER and CONTINUE ? sit at u 0 (b_over, cd_label); the order decides which copy of a letter is kept */
		cut_letters(a, &sheet, a->rb_label[0], a->rb_label[1], a->rb_label[2], 17, bust_label_raw("hud.stage"));
		cut_letters(a, &sheet, a->b_ready[0], a->b_ready[1], a->b_ready[2], 17, bust_label_raw("hud.ready"));
		cut_letters(a, &sheet, a->b_draw[0], a->b_draw[1], a->b_draw[2], 17, bust_label_raw("hud.draw"));
		cut_letters(a, &sheet, a->b_go[0], a->b_go[1], a->b_go[2], 17, bust_label_raw("hud.go"));
		cut_letters(a, &sheet, a->b_wins[0], a->b_wins[1], a->b_wins[2], 17, bust_label_raw("hud.wins"));
		cut_letters(a, &sheet, a->b_lose[0], a->b_lose[1], a->b_lose[2], 17, bust_label_raw("hud.you_lose"));
		cut_letters(a, &sheet, a->b_over[0], a->b_over[1], a->b_over[2], 17, bust_label_raw("hud.game_over"));
		cut_letters(a, &sheet, a->cd_label[0], a->cd_label[1], a->cd_label[2], 17, bust_label_raw("hud.continue"));
		bust_free(sheet.index);
	}
}

void bust_hud_art_free(bust_hud_art *const a, bust_renderer *const r)
{
	if (a->tex) {
		bust_gfx_free_texture(r, a->tex);
	}
	if (a->tex_btn) {
		bust_gfx_free_texture(r, a->tex_btn);
	}
	if (a->tex_fx) {
		bust_gfx_free_texture(r, a->tex_fx);
	}
	a->tex_fx = 0;
	if (a->tex_lvl) {
		bust_gfx_free_texture(r, a->tex_lvl);
	}
	if (a->tex_no_pad) {
		bust_gfx_free_texture(r, a->tex_no_pad);
	}
	a->tex_no_pad = 0;
	for (int i = 0; i < bust_roster_count(); i++) {
		if (a->name_tex[i]) {
			bust_gfx_free_texture(r, a->name_tex[i]);
		}
	}
	memset(a, 0, sizeof(*a));
}

bool bust_hud_art_ready(bust_hud_art const *const a) { return a && a->tex != 0; }

int bust_hud_art_name_width(bust_hud_art const *const a, int const m)
{
	return a && m >= 0 && m < BUST_ROSTER_MAX && a->name_tex[m] ? a->name_w[m] : 0;
}

/* One hud_sprite: a w x h window of the sheet at (u, v), top-left at (x, y). */
static void sprite_blend(u32 const tex, int const row, bust_blend const blend, bust_renderer *const r, int x, int const y, int u, int const v, int const w, int const h)
{
	bust_poly p;
	bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	bust_poly_window(&p, tex, (u32)row, (f32)u, (f32)v, (f32)(u + w), (f32)(v + h));
	p.blend = blend;
	bust_gfx_submit(r, &p);
}

/* The same at a brightness (0x80: the texels as they are): a HUD part's fade into view. */
static void sprite_shade(u32 const tex, int const row, bust_blend const blend, bust_renderer *const r, int x, int const y, int u, int const v, int const w, int const h, int const shade)
{
	bust_poly p;
	bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	bust_poly_window(&p, tex, (u32)row, (f32)u, (f32)v, (f32)(u + w), (f32)(v + h));
	bust_poly_flat(&p, (u8)shade, (u8)shade, (u8)shade, 0);
	p.blend = blend;
	bust_gfx_submit(r, &p);
}

static void sprite_t(u32 const tex, int const row, bust_renderer *const r, int x, int const y, int u, int const v, int const w, int const h)
{
	sprite_blend(tex, row, BUST_BLEND_OPAQUE, r, x, y, u, v, w, h);
}

void bust_hud_art_draw_no_pad(bust_hud_art const *const a, bust_renderer *const r)
{
	if (!a || !a->tex_no_pad) {
		return;
	}
	int const ox = bust_gfx_origin_x(r), oy = bust_gfx_origin_y(r);
	sprite_t(a->tex_no_pad, 0, r, ox + 256 - a->no_pad_w / 2, oy + bust_lay_i("pause.no_pad", 4), 0, 0, a->no_pad_w, a->no_pad_h);
}

void bust_hud_art_icon(bust_hud_art const *const a, bust_renderer *const r, int x, int const y, int u, int const v, int const row)
{
	if (a && a->tex_btn) {
		sprite_t(a->tex_btn, row, r, x, y, u, v, bust_lay_i("hud_art.glyph", 0), bust_lay_i("hud_art.glyph", 1));
	}
}

/* A prompt glyph of the sheet; a step already entered (ENTERED STEPS) is the plain glyph dimmed, raised on the beat's flash
 * (clut 0) to BUST_HUD_DIM_FLASH instead of lit. */
static void prompt_glyph(bust_hud_art const *const a, int const clut, bust_renderer *const r, int const x, int const y, int const u, int const v, bool const dim)
{
	s16 const *const gl = bust_layv("hud_art.glyph");
	if (dim) {
		sprite_shade(a->tex_btn, 1, BUST_BLEND_OPAQUE, r, x, y, u, v, gl[0], gl[1], clut == 0 ? BUST_HUD_DIM_FLASH : BUST_HUD_DIM_SHADE);
	} else {
		sprite_t(a->tex_btn, clut, r, x, y, u, v, gl[0], gl[1]);
	}
}

void bust_hud_art_prompt_row(bust_hud_art const *const a, bust_renderer *const r, int const side, u8 const *const steps, int const len, int x, int const y,
	int clut_btn, int clut_dir, int const done)
{
	if (!a->tex_btn) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	s16 const *const gl = bust_layv("hud_art.glyph"), *const bt = bust_layv("hud_art.buttons"), *const ar = bust_layv("hud_art.arrows");
	int const pitch = bust_lay_i("hud.prompt", 3);
	int u = 0;
	x += (6 - len) * pitch;
	for (int i = 0; i < len; i++) {
		u8 const b = steps[i];
		bool const dim = i < done;
		if (b == 0) {
			x += pitch;
		} else if (b < 0x10) {
			/* the circle, then the cross: the sheet's under ORIGINAL, else the icon set's (bust_hud_face) */
			if (b & 2) {
				if (!(dim ? bust_hud_face_dimmed(r, side, ox + x, y, gl[0], gl[1], 2, clut_btn == 0) : bust_hud_face(r, side, ox + x, y, gl[0], gl[1], 2, clut_btn == 0))) {
					prompt_glyph(a, clut_btn, r, ox + x, y, bt[0], bt[1], dim);
				}
				x += pitch;
			}
			if (b & 4) {
				if (!(dim ? bust_hud_face_dimmed(r, side, ox + x, y, gl[0], gl[1], 4, clut_btn == 0) : bust_hud_face(r, side, ox + x, y, gl[0], gl[1], 4, clut_btn == 0))) {
					prompt_glyph(a, clut_btn, r, ox + x, y, bt[2], bt[3], dim);
				}
				x += pitch;
			}
		} else {
			int const dir = b >> 4;
			if (dir == 1) {
				u = ar[0];
			} else if (dir == 2) {
				u = ar[1];
			} else if (dir == 4) {
				u = ar[2];
			} else if (dir == 8) {
				u = ar[3];
			}
			prompt_glyph(a, clut_dir, r, ox + x, y, u, ar[4], dim);
			x += pitch;
		}
	}
}

void bust_hud_art_markers(bust_hud_art const *const a, bust_renderer *const r, int x, int const y, int hi, int hi5, bool const off)
{
	if (!a->tex_btn) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	s16 const *const mk = bust_layv("hud_art.markers");   /* six windows (u v), then w h */
	for (int i = 0; i < 6; i++) {
		int const row = off ? 3 : i == 5 ? 5 + hi5 : 3 + hi;   /* clut 0x140 / 0xc0 plus -64 when lit */
		sprite_blend(a->tex_btn, row, BUST_BLEND_AVG, r, ox + x + i * bust_lay_i("hud.prompt", 3), y, mk[2 * i], mk[2 * i + 1], mk[12], mk[13]);
	}
}

/* A scaled sprite centred on (cx, cy) (the emitter 0x80035678): scale is 4096 = 1.0. */
static void scaled(u32 const tex, int const row, bust_renderer *const r, int const cx, int const cy, int const u, int const v, int const w, int h, int const scale)
{
	int const sw = w * scale >> 12, sh = h * scale >> 12;
	bust_poly q;
	int const x0 = cx - sw / 2, y0 = cy - sh / 2;
	bust_poly_quad(&q, (f32)x0, (f32)y0, (f32)(x0 + sw), (f32)(y0 + sh));
	bust_poly_window(&q, tex, (u32)row, (f32)u, (f32)v, (f32)(u + w), (f32)(v + h));
	bust_gfx_submit(r, &q);
}

/* A tiny hash for the popup's jitter, so the HUD does not draw from the game's random state. */
static int jitter(u32 const tick, u32 const salt, int const span)
{
	u32 h = tick * 2654435761u + salt * 40503u;
	h ^= h >> 15;
	return (int)(h % (u32)span);
}

/* The combo popup (combo_popup 0x800261d0) for combos 2..7 at (x, y): it jitters by 1 pixel (2..4) or
 * 3 (5..7). 2..4: the number glyph and the fixed suffix (u 0xb8, v 0x28, 0x40 x 0x18), palette row 4 of
 * kyotu20; 5..7: one big word sprite scaled 0.75..1.4 about its centre, palette row |combo - 7|. */
static void combo_popups(bust_hud_art const *const a, bust_renderer *const r, bust_battle_state const *const b)
{
	int const ox = bust_gfx_origin_x(r);
	u32 const tick = b->clock.tick;
	for (int p = 0; p < 2; p++) {
		int const combo = b->ctx.ps[p].combo;
		if (combo < 2 || combo > 7 || !bust_battle_hud_part(b, 0, p)) {
			continue;
		}
		s16 const *const cm = bust_layv("hud.combo"), *const cs = bust_layv("hud_art.combo");
		int x = p * cm[2] + cm[0], y = cm[1], jx, jy;
		if (combo < 5) {
			jx = x - 1 + jitter(tick, 1 + p, 3);
			jy = y - 1 + jitter(tick, 3 + p, 3);
			u8 const *const g = a->combo_glyph[combo - 2];
			int const y2 = jy - cs[4], x2 = jx - ((g[2] + cs[2]) >> 1);
			sprite_t(a->tex, 4, r, ox + x2, y2, g[0], g[1], g[2], g[3]);
			sprite_t(a->tex, 4, r, ox + x2 + g[2], y2, cs[0], cs[1], cs[2], cs[3]);
		} else {
			jx = x - 3 + jitter(tick, 5 + p, 7);
			jy = y - 3 + jitter(tick, 7 + p, 7);
			u8 const *const g = a->combo_glyph[combo - 1];
			int const scale = jitter(tick, 11 + p, 16) * 0x80 + 0xc00;
			scaled(a->tex, (combo < 7 ? 7 - combo : combo - 7), r, ox + jx, jy, g[0], g[1], g[2], g[3], scale);
		}
	}
}

/* The attack-stock icons (hud_stock_icons 0x80023e88) and the level plates (hud_plate_p0/p1). NTSC-U draws the icons at
 * y 22 and the plates 18 lines higher (decomp/c_80022958_hud.c): with the 240-line layout centred (+8), y 30 and 0xcd. */
#define STOCK_Y bust_lay_i("hud.stock", 2)
static void stock_and_plates(bust_hud_art const *const a, bust_renderer *const r, bust_battle_state const *const b, bool const button)
{
	int const ox = bust_gfx_origin_x(r);
	s16 const *sk = bust_layv("hud.stock"), *const sw = bust_layv("hud_art.stock"), *const lv = bust_layv("hud_art.level");
	bool const turn_on = BUST_BG_TURN(b->ctx.gate) != 0;
	for (int p = 0; p < 2; p++) {
		int count = b->ctx.ps[p].energy;
		/* the Tutorial's attacks held off: two icons all the same, still and in the dimmed row, the human's darker (off) */
		bool off = b->tutorial && b->tut_attack_off[p];
		if (off && b->tut_attack_kept[p] >= 0) {
			count = b->tut_attack_kept[p];   /* held with the stock it keeps: its icons as they are */
			off = false;
		} else if (off) {
			count = 2;
		}
		if (a->tex_btn && count > 0 && count <= 8 && !b->practice && bust_battle_hud_part(b, BUST_TUT_HUD_STOCK, p)) {   /* nor hud_stock_icons */
			int x = p * sk[1] + sk[0];
			if (x > sk[5] && count > 2) {
				x -= (count - 2) * sk[3];
			}
			int const phase = turn_on || off ? 0 : b->ctx.beat_counter % 4;
			int row = (turn_on || off ? 1 : 0) + 0xc;
			int const shade = bust_battle_hud_shade(b, p, true) * (off && p == b->human ? 0x48 : 0x80) / 0x80;
			for (int i = 0; i < count; i++, x += sk[3]) {
				int frame = a->stock_frame[phase];
				if (frame < 0) {
					frame = 0;
				}
				sprite_shade(a->tex_btn, row, BUST_BLEND_OPAQUE, r, ox + x, STOCK_Y, frame * sw[0], sw[1], sw[2], frame == 1 ? sw[4] : sw[3], shade);
			}
		}
		/* ATTACK BUTTON: beside where two icons stand (player 1's leftmost, player 2's rightmost do not move with the count) */
		if (button && bust_battle_attack_button_side(b, p) && bust_battle_hud_part(b, BUST_TUT_HUD_STOCK, p)) {
			int const x0 = ox + p * sk[1] + sk[0];
			bust_hud_attack_button(r, b, p, p == 0 ? x0 : x0 + sk[3] + sw[2], STOCK_Y, sw[3]);
		}
		if (a->tex_lvl && !b->practice && bust_battle_hud_part(b, BUST_TUT_HUD_GAUGE, p)) {   /* practice (mode22_run) draws no hud_portrait */
			int level = b->ctx.ps[p].level;
			if (level < 0) {
				level = 0;
			}
			if (level > 6) {
				level = 6;
			}
			sprite_shade(a->tex_lvl, level, BUST_BLEND_SUBTRACTIVE, r, ox + lv[p], lv[2], lv[3], lv[4 + p], lv[6], lv[7], bust_battle_hud_shade(b, p, false));
		}
	}
}

void bust_hud_art_stock_icon(bust_hud_art const *const a, bust_renderer *const r, int const x, int const y, bool const lit)
{
	s16 const *const sw = bust_layv("hud_art.stock");
	if (a->tex_btn) {
		sprite_t(a->tex_btn, lit ? 0xc : 0xd, r, x, y, 0, sw[1], sw[2], sw[3]);
	}
}

void bust_hud_art_level_plate(bust_hud_art const *const a, bust_renderer *const r, int const x, int const y, int const level)
{
	s16 const *const lv = bust_layv("hud_art.level");
	if (a->tex_lvl) {
		sprite_blend(a->tex_lvl, level < 0 ? 0 : level > 6 ? 6 : level, BUST_BLEND_SUBTRACTIVE, r, x, y, lv[3], lv[4], lv[6], lv[7]);
	}
}

static void prompts(bust_hud_art const *const a, bust_renderer *const r, bust_battle_state const *const b, bool const mark)
{
	/* Both players' rows (hud_frame): y 0x6e and 0x83, x = p * 0x100 + 0x32; the markers sit under each
	 * row at x p * 0x100 + 0x2f, y - 2. Nothing while the countdown is <= 1, in wind-up or after a
	 * finished special. Practice's hud_status (0x80033348) draws its one row every tick of the play, gated only by the
	 * prompts option (0x80068768). */
	for (int p = 0; p < 2; p++) {
		bust_player_state const *const ps = &b->ctx.ps[p];
		if (!bust_battle_hud_part(b, 0, p)) {
			continue;
		}
		if (!b->practice && !b->tut_prompts_show && (b->ctx.beat_countdown <= 1 || (ps->flags & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE)))) {
			continue;
		}
		int const sub = bust_beat_sub_tick(&b->clock);
		int const phase = b->ctx.beat_counter % 4, prev = phase == 0 ? 3 : phase - 1;
		int clut_btn = 1, clut_dir = 1;
		if (sub < 9) {
			if (phase == 0) {
				clut_btn = 0;
			} else {
				clut_dir = 0;
			}
		}
		int hi = 0, hi5 = 0;
		if (sub < 5) {
			if (prev == 3) {
				hi5 = -1;
			} else {
				hi = -1;
			}
		}
		/* practice's freeze beat (a finished special, or the wind-up): the row stays, unlit, its confirm marker too, as the
		 * port's disabled look */
		bool const off = b->practice && (ps->flags & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE));
		if (off) {
			clut_btn = clut_dir = 1; hi = hi5 = 0;
		}
		s16 const *const pr = bust_layv("hud.prompt");
		for (int row = 0; row < b->hud_count[p] && row < 2; row++) {
			bust_steps const *const st = &b->hud[p][row].steps;
			int const y = pr[row];
			bust_hud_art_markers(a, r, p * pr[8] + pr[4], y + pr[5], hi, hi5, off);
			bust_hud_art_prompt_row(a, r, p, st->step, st->len, p * pr[8] + pr[2], y, clut_btn, clut_dir, mark ? bust_battle_steps_entered(b, p, row) : 0);
		}
	}
}

static void hud_word(bust_hud_art const *const a, bust_renderer *const r, char const *const text, int x, int const y)
{
	bool last = false;
	s16 const *const wd = bust_layv("hud_art.words");   /* a space, the letters' overlap, their height */
	for (char const *c = text; *c; c++) {
		if (*c == ' ') {
			x += wd[0]; last = false; continue;
		}
		if (*c < 'A' || *c > 'Z' || !a->letter_w[*c - 'A']) {
			continue;
		}
		int i = *c - 'A';
		if (last) {
			x -= wd[1];
		}
		sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, x, y, a->letter_u[i], a->letter_v[i], a->letter_w[i], wd[2]);
		x += a->letter_w[i];
		last = true;
	}
}

/* A centred banner: x = (0x200 - w) >> 1. */
static void banner(bust_hud_art const *const a, bust_renderer *const r, u8 const *const g, int const y)
{
	int const ox = bust_gfx_origin_x(r);
	sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + ((0x200 - g[2]) >> 1), y, g[0], g[1], g[2], g[3]);
}

/* A round digit's row: the Japanese sheet holds 8 and 9 a row lower (the countdown's, cd_digit_v_low set), the others on
 * the round's row */
static int round_digit_v(bust_hud_art const *const a, int const d) { return a->cd_digit_v_low && d >= 8 ? a->cd_digit_v : a->rb_digit_v; }

void bust_hud_art_wins_layout(bust_hud_art const *const a, int const name_width, int *const name_x, int *const wins_x)
{
	/* hud_name_banner 0x80027794: the name at 0x100 - (word + name) / 2, the gap left out of the centring; the word 12 after
	 * the name, right after it in Spanish (language byte 4, 0x80027964: its art begins with its own comma, ",¡GANAS!").
	 * Checked against the real Spanish frame (HEAT 74 wide at x 148, the word 142 wide at 222): centring on name + gap + word
	 * would put every language's pair 6 left of the original's */
	int const gap = bust_lang_letter() == 'S' ? 0 : bust_lay_i("hud_art.wins_gap", 0);
	*name_x = 0x100 - ((a->b_wins[2] + name_width) >> 1);
	*wins_x = *name_x + name_width + gap;
}

void bust_hud_art_draw(bust_hud_art const *const a, bust_renderer *const r, bust_battle_state const *const b, bust_settings const *const settings)
{
	if (!bust_hud_art_ready(a) || !b->rules) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	s16 const *const by = bust_layv("hud.banner_y");   /* the banners', the WINS / CONTINUE label's, the countdown digit's y */
	/* The intro's banner (bust_battle_intro_banner). */
	char const *const single = bust_label_raw("hud.single_stage");   /* the port's Free Play: one round, no stage number */
	int const sw = b->free_play ? bust_hud_art_word_width(a, single) : -1;
	switch (b->tut_banner_off ? BUST_INTRO_BANNER_NONE : bust_battle_intro_banner(b, sw > 0)) {
	case BUST_INTRO_BANNER_SINGLE: hud_word(a, r, single, ox + ((0x200 - sw) >> 1), by[0]); break;
	case BUST_INTRO_BANNER_STAGE: {
		int const cursor = b->ladder.cursor, n = cursor + 1;
		int const lw = a->rb_label[2], lh = a->rb_label[3];
		int const gap = bust_lay_i("hud_art.round", 0);   /* hud_round_banner's label-digit gap */
		int const total = n < 10 ? lw + gap + a->rb_digit_w[n]
			: lw + gap + a->rb_digit_w[n / 10] + a->rb_digit_w[n % 10];
		int x = (0x200 - total) >> 1;
		sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + x, by[0], a->rb_label[0], a->rb_label[1], lw, lh);
		x += gap + lw;
		int const dy = lh + bust_lay_i("hud_art.round", 1);
		if (n < 10) {
			sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + x, dy, a->rb_digit_u[n], round_digit_v(a, n), a->rb_digit_w[n], bust_lay_i("hud_art.words", 2));
		} else {
			sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + x, dy, a->rb_digit_u[n / 10], round_digit_v(a, n / 10), a->rb_digit_w[n / 10], bust_lay_i("hud_art.words", 2));
			x += a->rb_digit_w[n / 10];
			sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + x, dy, a->rb_digit_u[n % 10], round_digit_v(a, n % 10), a->rb_digit_w[n % 10], bust_lay_i("hud_art.words", 2));
		}
		break;
	}
	case BUST_INTRO_BANNER_READY: banner(a, r, a->b_ready, by[0]); break;
	case BUST_INTRO_BANNER_GO: banner(a, r, a->b_go, by[0]); break;
	default: break;
	}
	/* The result: "<name> WINS!" for the leader, YOU LOSE for the human behind (ladder), DRAW on a tie in
	 * versus; the continue countdown and GAME OVER for the human who lost the ladder round. */
	/* the 1P ending shows the active dancer's banner from its line on (end_state 1); the finale only its flash */
	if ((b->phase == BUST_PHASE_RESULT || b->end_banner) && !b->practice && b->fin_state == 0 && !b->result_hidden) {
		bool const tie = b->ctx.score[0] == b->ctx.score[1];
		if (b->versus && tie) {
			banner(a, r, a->b_draw, by[0]);
		}
		if (b->cd_state == 0 && !(b->versus && tie)) {
			int const leader = b->ctx.score[0] >= b->ctx.score[1] ? 0 : 1;
			bool const human_ahead = b->versus ? true : (b->ctx.ps[b->human].flags & BUST_PF_AHEAD) != 0;
			if (human_ahead) {
				int const m = b->ctx.moveset[b->versus ? leader : b->human];
				if (m >= 0 && m < BUST_ROSTER_MAX) {
					int nx, wx;
					int const nw = bust_hud_art_name_width(a, m);
					bust_hud_art_wins_layout(a, nw ? nw : (int)strlen(b->data.name[m]) * 6, &nx, &wx);
					if (nw) {
						sprite_t(a->name_tex[m], a->name_row[m], r, ox + nx, by[1], a->name_u[m], a->name_v[m], nw, bust_lay_i("hud_art.words", 2));
					}
					sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + wx, by[1], a->b_wins[0], a->b_wins[1], a->b_wins[2], a->b_wins[3]);
				}
			} else {
				banner(a, r, a->b_lose, by[0]);
			}
		}
		if (b->cd_state == 1) {
			/* label at y 0x6c, the seconds left (step / 50) at y 0x8a, both centred */
			int const n = (b->cd_step / 50) % 10;
			int const lh = bust_lay_i("hud_art.words", 2);
			sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + ((0x200 - a->cd_label[2]) >> 1), by[1], a->cd_label[0], a->cd_label[1], a->cd_label[2], lh);
			int const dv = a->cd_digit_v_low && n < 8 ? a->cd_digit_v_low : a->cd_digit_v;
			sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, ox + ((0x200 - a->cd_digit_w[n]) >> 1), by[2], a->cd_digit_u[n], dv, a->cd_digit_w[n], lh);
		} else if (b->cd_state == 2) {
			banner(a, r, a->b_over, by[1]);
		}
	}
	/* The finale's flash (hud_banner_flash 0x80026660): the 0xc0 x 0x22 word at (0x100, 0x80), scaled 0.75..1.4,
	 * palette row 3, while the song opens and for the cheer's first 0x3d ticks. */
	if (b->phase == BUST_PHASE_RESULT && b->fin_state >= 1 && b->fin_state <= 4
		&& (b->fin_state < 4 || b->clock.tick - b->dancer[b->human].start_tick < 0x3d)) {
		s16 const *const fl = bust_layv("hud_art.flash");
		scaled(a->tex, 3, r, ox + fl[0], fl[1], fl[2], fl[3], fl[4], fl[5], jitter(b->clock.tick, 17, 16) * 0x80 + 0xc00);
	}
	if (!bust_battle_hud_on(b)) {
		return;   /* hud_frame's parts: not after the stream's end */
	}
	if (a->tex_btn && (!settings || bust_settings_show_prompt(settings)) && (!settings || bust_settings_show_hud(settings))) {
		prompts(a, r, b, settings && bust_settings_entered_steps(settings));
	}
	if (!settings || bust_settings_show_hud(settings)) {
		stock_and_plates(a, r, b, settings && bust_settings_attack_button(settings)); combo_popups(a, r, b);
	}
}

bool bust_hud_art_draw_count(bust_hud_art const *const a, bust_renderer *const r, int const n)
{
	if (!bust_hud_art_ready(a) || n < 0 || n > 9 || !a->cd_digit_w[n]) {
		return false;
	}
	int const dv = a->cd_digit_v_low && n < 8 ? a->cd_digit_v_low : a->cd_digit_v;
	sprite_t(a->tex, BUST_HUD_ART_CLUT_ROW, r, bust_gfx_origin_x(r) + ((0x200 - a->cd_digit_w[n]) >> 1), bust_lay_i("hud.banner_y", 0), a->cd_digit_u[n], dv,
		a->cd_digit_w[n], bust_lay_i("hud_art.words", 2));
	return true;
}

void bust_hud_art_draw_fx(bust_hud_art const *const a, bust_renderer *const r, bust_scene const *const sc, bust_battle_state const *const b)
{
	if (!a->tex_btn || !sc || !b) {
		return;
	}
	mat4 const view = sc->cam.view;   /* the projection's x already carries the wide frame's shift (view.h x_shift) */
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		/* the last listed first: the original links each into the ordering table's bin in turn and the bin draws its newest
		 * first, so a sprite's subtractive layer (listed after it) lies under it */
		for (int i = b->fx_sprite_count[p] - 1; i >= 0; i--) {
			bust_fx_sprite const spv = bust_battle_fx_sprite_at(b, p, i), *const sp = &spv;   /* at the drawn time */
			vec3 const w = v3((f32)sp->x, (f32)sp->y, (f32)sp->z);
			vec3 const vv = mat_transform_point(view, w);
			f32 const otz = vv.z / 4.0f;
			if (otz < 0x18) {
				continue;
			}
			bust_projected pr;
			sc->projection.project(&sc->projection, &view, w, &pr, sc->projection.user);
			f32 const dx = (sp->w * (f32)sp->scale * 0x20 / 5.0f) / otz;
			f32 const dy = (sp->h * (f32)sp->scale * 4.0f) / otz;
			bust_poly q;
			f32 const cx = pr.x, cy = pr.y;
			u8 const bright = (u8)(sp->bright > 255 ? 255 : sp->bright < 0 ? 0 : sp->bright);
			bust_poly_quad(&q, cx - dx, cy - dy, cx + dx, cy + dy);
			u32 const tex = sp->pal && a->tex_fx ? a->tex_fx : a->tex_btn;
			bool const mirror = (sp->move[0] || sp->move[1] || sp->move[2]) &&
				mat_transform_dir(view, v3((f32)sp->move[0], (f32)sp->move[1], (f32)sp->move[2])).x < 0.0f;
			f32 const ua = (f32)sp->u, ub = (f32)(sp->u + sp->w);
			bust_poly_window(&q, tex, sp->clut_row, mirror ? ub : ua, sp->v, mirror ? ua : ub, (f32)(sp->v + sp->h));
			bust_poly_flat(&q, bright, bright, bright, pr.depth);
			q.blend = sp->blend == 0 ? BUST_BLEND_OPAQUE : sp->blend == 3 ? BUST_BLEND_SUBTRACTIVE : BUST_BLEND_ADDITIVE;
			bust_gfx_submit(r, &q);
		}
	}
}

/* fx_ring_draw: the glow disc of the burst kinds, a fan of 16 gouraud triangles. */
void bust_hud_art_draw_fx_rings(bust_renderer *const r, bust_scene const *const sc, bust_battle_state const *const b)
{
	if (!sc || !b) {
		return;
	}
	mat4 const view = sc->cam.view;   /* the projection's x already carries the wide frame's shift */
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_fx_ring ring;
		if (!bust_battle_fx_ring_at(b, p, &ring)) {
			continue;   /* at the drawn time */
		}
		vec3 const w = v3((f32)ring.x, (f32)ring.y, (f32)ring.z);
		f32 const otz = mat_transform_point(view, w).z / 4.0f;
		if (!(otz >= 0x60 && otz < 0x1060)) {
			continue;
		}
		bust_projected pr;
		sc->projection.project(&sc->projection, &view, w, &pr, sc->projection.user);
		s32 const scale = (s32)((f32)ring.radius / otz);
		f32 px[17], py[17];
		for (int i = 0; i < 16; i++) {
			s32 const c = (s32)(__builtin_cos(i * 256 * 6.283185307179586 / 4096.0) * 4096.0) * scale >> 12;
			s32 const s = (s32)(__builtin_sin(i * 256 * 6.283185307179586 / 4096.0) * 4096.0) * scale >> 12;
			px[i] = (f32)((c * 512) / 320) + pr.x;
			py[i] = (f32)s + pr.y;
		}
		px[16] = px[0]; py[16] = py[0];
		u8 const cr = (u8)(ring.r < 0 ? 0 : ring.r > 255 ? 255 : ring.r), cg = (u8)(ring.g < 0 ? 0 : ring.g > 255 ? 255 : ring.g),
			cb = (u8)(ring.b < 0 ? 0 : ring.b > 255 ? 255 : ring.b);
		for (int i = 0; i < 16; i++) {
			bust_poly q;
			memset(&q, 0, sizeof(q));
			q.nverts = 3; q.double_sided = true; q.blend = BUST_BLEND_ADDITIVE;
			q.x[0] = pr.x; q.y[0] = pr.y; q.x[1] = px[i]; q.y[1] = py[i]; q.x[2] = px[i + 1]; q.y[2] = py[i + 1];
			q.r[0] = cr; q.g[0] = cg; q.b[0] = cb;
			for (int k = 0; k < 3; k++) {
				q.depth[k] = pr.depth;
			}
			bust_gfx_submit(r, &q);
		}
	}
}
