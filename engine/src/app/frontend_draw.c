/* frontend_draw.c — the front end's screens. */
#include "frontend_draw.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../game/chart.h"
#include "../game/exe.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "../script/content.h"
#include "../script/custom_stage.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "../script/ui_style.h"
#include "../util/math.h"
#include "font_text.h"
#include "hit.h"
#include "hud.h"
#include "hud_art.h"
#include "list_draw.h"
#include "look.h"
#include "pad_icons.h"
#include "template.h"
#include "translate.h"
#include "ui_font.h"
#include "ui_record.h"
#include "ui_tree.h"
#include "upload.h"
#include "view_tables.h"

/* Both noise TIMs of a select sit in the VRAM page at x 512 (noise0 at y 128, noise1 at y 0); the overlays' texture window
 * (SetDrawMode with RECT {0, 0, 128, 128}) folds every texel into rows 0..127, so either descriptor samples noise1's
 * texels, and only the palette differs (.claude/docs/decomp/overlay_select.md "The intro"). The texture: noise1's texels with two
 * palette rows, noise0's and noise1's. */
static u32 load_noise(bust_assets *const assets, bust_renderer *const r, char const *const archive, u32 const e0, u32 const e1)
{
	u32 id = 0;
	bust_archive *const ar = bust_assets_archive(assets, archive);
	bust_texture n0, n1;
	if (!ar || !bust_archive_texture(ar, e0, &n0)) {
		return 0;
	}
	if (bust_archive_texture(ar, e1, &n1)) {
		u16 *const clut = n0.clut && n1.clut && n1.index ? bust_alloc(512 * sizeof(u16)) : NULL;
		if (clut) {
			memcpy(clut, n0.clut, 256 * sizeof(u16));
			memcpy(clut + 256, n1.clut, 256 * sizeof(u16));
			bust_free(n1.clut);
			n1.clut = clut;
			n1.clut_count = 2;
			id = bust_gfx_upload_texture(r, &n1);   /* takes n1's buffers */
		}
		bust_texture_free(&n1);
	}
	bust_texture_free(&n0);
	return id;
}

/* Entry `i` of the art set's `key` (scripts/assets/art/<set>.bdat) as a texture, its size into w / h; 0 without it. */
/* The custom stages' `select_image` pictures (custom_stage.h), loaded when the picker first shows one, freed with the screens'
 * art (release_custom_pictures). */
enum { CUSTOM_PICS = 64 };
static u32 g_custom_pic[CUSTOM_PICS];
static int g_custom_pic_w[CUSTOM_PICS], g_custom_pic_h[CUSTOM_PICS];
static bool g_custom_pic_tried[CUSTOM_PICS];

static u32 custom_stage_picture(bust_renderer *const r, int const stage)
{
	if (stage < 0 || stage >= CUSTOM_PICS) {
		return 0;
	}
	if (!g_custom_pic_tried[stage]) {
		g_custom_pic_tried[stage] = true;
		bust_custom_stage def;
		blob im;
		char const *const code = bust_stage_code(stage);
		if (code && bust_custom_stage_get(code, &def) && def.select_image[0]) {
			if (blob_read_file(&im, def.select_image)) {
				g_custom_pic[stage] = bust_upload_image(r, im.data, im.size, &g_custom_pic_w[stage], &g_custom_pic_h[stage]);
				blob_free(&im);
			}
			if (!g_custom_pic[stage]) {
				bust_errorf("stage %s: select_image %s is not a readable PNG or JPEG\n", code, def.select_image);
			}
		}
	}
	return g_custom_pic[stage];
}

static void release_custom_pictures(bust_renderer *const r)
{
	for (int i = 0; i < CUSTOM_PICS; i++) {
		if (g_custom_pic[i]) {
			bust_gfx_free_texture(r, g_custom_pic[i]);
		}
		g_custom_pic[i] = 0;
		g_custom_pic_tried[i] = false;
	}
}

/* ASCIFONT's empty palette row the select's dim name colours go into (load_screens) */
enum { SEL_FONT_ROW = 14 };

/* The art set's `key` as a select's noise (its two entries, load_noise). */
static u32 art_noise(bust_assets *a, bust_renderer *const r, char const *const key)
{
	char archive[64];
	u32 e[2];
	return bust_art_entries(key, archive, sizeof archive, e, 2) == 2 ? load_noise(a, r, archive, e[0], e[1]) : 0;
}

/* The four most used non-zero indices of a w x h block of an indexed texture, most used first. */
static void top_indices(bust_texture const *t, int const u, int const v, int const w, int const h, int out[4])
{
	int count[256] = { 0 };
	for (int y = v; y < v + h && y < (int)t->h; y++) {
		for (int x = u; x < u + w && x < (int)t->w; x++) {
			count[t->index[(size_t)y * t->w + (size_t)x]]++;
		}
	}
	for (int k = 0; k < 4; k++) {
		int best = 0;
		for (int i = 1; i < 256; i++) {
			if (count[i] > count[best]) {
				best = i;
			}
		}
		out[k] = count[best] ? best : 0;
		count[best] = -1;
	}
}

/* OPTION.DFS entry 4 with one palette row added (OPT_SHEET_SWAPPED_ROW): row 1 with the OPTIONS label's (0, 184, 137 x 17)
 * fill, stroke and edge indices given the colours OPTION's (0, 18, 144 x 18) have in row 1, so OPTIONS draws in the other
 * headers' colours (on the disc its fill and stroke are swapped). Read from the sheet: OPTIONS's most used index
 * shows 0xce5200 (the others' stroke), its second 0xffe700 (the others' fill). */
enum { OPT_SHEET_SWAPPED_ROW_FROM = 1 };
static int opt_sheet_swapped_row = 1;
u32 bust_fe_load_option_labels(bust_assets *const assets, bust_renderer *const r, int *const swapped_row)
{
	char archive[64];
	u32 entry;
	if (!bust_art_entry("option_labels", bust_lang(), archive, sizeof archive, &entry)) {
		return 0;   /* Font.tim of the language */
	}
	bust_archive *const ar = bust_assets_archive(assets, archive);
	bust_texture t;
	if (!ar || !bust_archive_texture(ar, entry, &t)) {
		return 0;
	}
	opt_sheet_swapped_row = OPT_SHEET_SWAPPED_ROW_FROM;
	if (!bust_lang() && t.index && t.clut && t.clut_count > OPT_SHEET_SWAPPED_ROW_FROM) {
		u16 *const clut = bust_alloc((size_t)(t.clut_count + 1) * 256 * sizeof(u16));
		if (clut) {
			memcpy(clut, t.clut, (size_t)t.clut_count * 256 * sizeof(u16));
			u16 const *const src = t.clut + OPT_SHEET_SWAPPED_ROW_FROM * 256;
			u16 *const row = clut + (size_t)t.clut_count * 256;
			memcpy(row, src, 256 * sizeof(u16));
			int a[4], b[4];
			top_indices(&t, 0, 18, 144, 18, a);
			top_indices(&t, 0, 184, 137, 17, b);
			for (int k = 0; k < 4; k++) {
				if (a[k] && b[k]) {
					row[b[k]] = src[a[k]];
				}
			}
			bust_free(t.clut);
			t.clut = clut;
			opt_sheet_swapped_row = (int)t.clut_count;
			t.clut_count++;
		}
	}
	if (swapped_row) {
		*swapped_row = opt_sheet_swapped_row;
	}
	return bust_gfx_upload_texture(r, &t);
}

/* The art of the screens a battle never shows (the title, the logos, the selects, the versus select, the credits): released
 * while a round runs (bust_fe_art_release_screens), loaded again by the first screen that needs it. */
static void load_screens(bust_fe_art *const art, bust_assets *const assets, bust_renderer *const r)
{
	/* the archives and entries are the art set's (scripts/assets/art/<set>.bdat) */
	art->title_h = 256;
	art->title[0] = bust_upload_art(r, assets, "title", 0, NULL, &art->title_h);
	art->title[1] = bust_upload_art(r, assets, "title", 1, NULL, NULL);
	art->title_legal = bust_upload_art(r, assets, "title_legal", 0, NULL, NULL);
	art->sel_sheet = 0;   /* the Japanese sheet: other windows (sel_row_ja) */
	art->sel_font_row = 1;
	{
		/* the names not on the sheet (the unlockable slots) in font 2 with the sheet's own colours: the font's palette 0 (its
		 * texture's row 4) is the sheet's cursor row 0 already; the sheet's row 3 (the others') is copied into the font's
		 * free texture row SEL_FONT_ROW, font 2's palette SEL_FONT_ROW - its base row. The sheet's palette is read from the
		 * uploaded texture (the archive's copy may hold none). Without it, palette 1 (the nearest of the font's own). */
		char archive[64];
		u32 e;
		bust_texture t;
		bust_archive *const ar = bust_art_entry("sel_sheet", 0, archive, sizeof archive, &e) ? bust_assets_archive(assets, archive) : NULL;
		if (ar && bust_archive_texture(ar, e, &t)) {
			art->sel_sheet = bust_gfx_upload_texture(r, &t);
			bust_gfx_lettering(r, art->sel_sheet);
			bust_texture_free(&t);
			u16 row3[16];
			int const base = bust_font_face[2][2];
			if (art->font.tex && art->sel_sheet && bust_gfx_texture_clut_row(r, art->sel_sheet, 3, row3, 16)) {
				for (int k = 0; k < 16; k++) {
					if (row3[k] & 0x7fff) {
						row3[k] &= 0x7fff;   /* as the font's row 4 holds the sheet's row 0 */
					}
				}
				if (SEL_FONT_ROW > base && bust_gfx_texture_set_clut_row(r, art->font.tex, SEL_FONT_ROW, row3, 16)) {
					art->sel_font_row = SEL_FONT_ROW - base;
				}
			}
		}
	}
	art->vs_panel = bust_upload_art(r, assets, "vs_panel", 0, NULL, NULL);
	art->vs_sheet = bust_upload_art(r, assets, "vs_sheet", bust_lang(), NULL, NULL);   /* the language's label sheet (ST_SEL.BPE 16 .. 20) */
	if (!art->vs_sheet) {
		art->vs_sheet = bust_upload_art(r, assets, "vs_sheet", 0, NULL, NULL);
	}
	bust_gfx_lettering(r, art->vs_sheet);
	for (int i = 0; i < 14; i++) {
		art->vs_cell[i] = bust_upload_art(r, assets, "vs_cell", i, NULL, NULL);
	}
	for (int i = 0; i < 11; i++) {
		art->vs_stage[i] = bust_upload_art(r, assets, "vs_stage", i, NULL, NULL);
	}
	for (int i = 0; i < 14; i++) {
		art->sel_portrait[i] = bust_upload_art(r, assets, "sel_portrait", i, &art->sel_portrait_w[i], &art->sel_portrait_h[i]);
	}
	art->sel_titlebar = bust_upload_art(r, assets, "sel_titlebar", 0, NULL, NULL);
	art->sel_right = bust_upload_art(r, assets, "sel_right", 0, NULL, NULL);
	art->sel_curtain = bust_upload_art(r, assets, "sel_curtain", 0, NULL, NULL);
	for (int i = 0; i < 14; i++) {
		art->sel_emblem[i] = bust_upload_art(r, assets, "sel_emblem", i, NULL, NULL);
	}
	art->sel_noise = art_noise(assets, r, "sel_noise");
	art->vs_noise = art_noise(assets, r, "vs_noise");
	for (int i = 0; i < 10; i++) {
		art->logo_h[i] = 256; art->logo[i] = bust_upload_art(r, assets, "logo", i, NULL, &art->logo_h[i]);
	}
	art->credit_font = bust_upload_art(r, assets, "credit_font", 0, NULL, NULL);
	bust_gfx_lettering(r, art->credit_font);
	for (int i = 0; i < 12; i++) {
		art->credit_pic[i] = bust_upload_art(r, assets, "credit_pic", i, NULL, NULL);
	}
	for (int i = 0; i < 5; i++) {
		art->credit_emblem[i] = bust_upload_art(r, assets, "credit_emblem", i, &art->credit_emblem_w[i], &art->credit_emblem_h[i]);
	}
	art->screens = true;
}

static void free_screens(bust_fe_art *const art, bust_renderer *const r)
{
	for (int i = 0; i < 2; i++) {
		if (art->title[i]) {
			bust_gfx_free_texture(r, art->title[i]);
		}
	}
	if (art->title_legal) {
		bust_gfx_free_texture(r, art->title_legal);
	}
	if (art->sel_sheet) {
		bust_gfx_free_texture(r, art->sel_sheet);
	}
	if (art->vs_panel) {
		bust_gfx_free_texture(r, art->vs_panel);
	}
	if (art->vs_sheet) {
		bust_gfx_free_texture(r, art->vs_sheet);
	}
	for (int i = 0; i < 14; i++) {
		if (art->vs_cell[i]) {
			bust_gfx_free_texture(r, art->vs_cell[i]);
		}
	}
	for (int i = 0; i < 11; i++) {
		if (art->vs_stage[i]) {
			bust_gfx_free_texture(r, art->vs_stage[i]);
		}
	}
	release_custom_pictures(r);
	for (int i = 0; i < 14; i++) {
		if (art->sel_portrait[i]) {
			bust_gfx_free_texture(r, art->sel_portrait[i]);
		}
	}
	if (art->sel_titlebar) {
		bust_gfx_free_texture(r, art->sel_titlebar);
	}
	if (art->sel_noise) {
		bust_gfx_free_texture(r, art->sel_noise);
	}
	if (art->vs_noise) {
		bust_gfx_free_texture(r, art->vs_noise);
	}
	if (art->sel_right) {
		bust_gfx_free_texture(r, art->sel_right);
	}
	if (art->sel_curtain) {
		bust_gfx_free_texture(r, art->sel_curtain);
	}
	for (int i = 0; i < 14; i++) {
		if (art->sel_emblem[i]) {
			bust_gfx_free_texture(r, art->sel_emblem[i]);
		}
	}
	for (int i = 0; i < 10; i++) {
		if (art->logo[i]) {
			bust_gfx_free_texture(r, art->logo[i]);
		}
	}
	if (art->credit_font) {
		bust_gfx_free_texture(r, art->credit_font);
	}
	for (int i = 0; i < 12; i++) {
		if (art->credit_pic[i]) {
			bust_gfx_free_texture(r, art->credit_pic[i]);
		}
	}
	for (int i = 0; i < 5; i++) {
		if (art->credit_emblem[i]) {
			bust_gfx_free_texture(r, art->credit_emblem[i]);
		}
	}
	memset(art->title, 0, sizeof art->title);
	art->title_legal = art->sel_sheet = art->vs_panel = art->vs_sheet = art->sel_titlebar = art->sel_noise = art->vs_noise = 0;
	art->sel_right = art->sel_curtain = art->credit_font = 0;
	memset(art->vs_cell, 0, sizeof art->vs_cell); memset(art->vs_stage, 0, sizeof art->vs_stage);
	memset(art->sel_portrait, 0, sizeof art->sel_portrait); memset(art->sel_emblem, 0, sizeof art->sel_emblem);
	memset(art->logo, 0, sizeof art->logo); memset(art->credit_pic, 0, sizeof art->credit_pic);
	memset(art->credit_emblem, 0, sizeof art->credit_emblem);
	art->screens = false;
	art->portraits = false;
}

void bust_fe_art_release_screens(bust_fe_art *const art, bust_renderer *const r)
{
	if (art && art->screens) {
		free_screens(art, r);
	}
}

void bust_fe_art_ensure_portraits(bust_fe_art *const art, bust_renderer *const r)
{
	if (!art || art->screens || art->portraits || !art->assets) {
		return;
	}
	int const mark = bust_assets_mark(art->assets);
	for (int i = 0; i < 14; i++) {
		art->sel_portrait[i] = bust_upload_art(r, art->assets, "sel_portrait", i, &art->sel_portrait_w[i], &art->sel_portrait_h[i]);
	}
	bust_assets_release_since(art->assets, mark);
	art->portraits = true;
}

void bust_fe_art_release_portraits(bust_fe_art *const art, bust_renderer *const r)
{
	if (!art || !art->portraits) {
		return;
	}
	for (int i = 0; i < 14; i++) {
		if (art->sel_portrait[i]) {
			bust_gfx_free_texture(r, art->sel_portrait[i]);
		}
	}
	memset(art->sel_portrait, 0, sizeof art->sel_portrait);
	art->portraits = false;
}

void bust_fe_art_ensure_screens(bust_fe_art *const art, bust_renderer *const r)
{
	if (!art || art->screens || !art->assets) {
		return;
	}
	bust_fe_art_release_portraits(art, r);   /* the screens' load has its own */
	int const mark = bust_assets_mark(art->assets);   /* the textures are copies: the archives go back at once */
	load_screens(art, art->assets, r);
	bust_assets_release_since(art->assets, mark);
}

/* Entry `texels` of the archive through entry `palette`'s palettes; 0 when either does not read. */
static u32 upload_pair(bust_renderer *const r, bust_archive *ar, u32 const texels, u32 const palette)
{
	bust_texture tx, cl;
	if (!bust_archive_texture(ar, texels, &tx)) {
		return 0;
	}
	if (texels != palette && bust_archive_texture(ar, palette, &cl)) {
		u16 *const own = tx.clut;   /* swapped: each texture frees the buffers it is left with */
		tx.clut = cl.clut;
		tx.clut_count = cl.clut_count;
		cl.clut = own;
		bust_texture_free(&cl);
	}
	u32 const id = bust_gfx_upload_texture(r, &tx);
	bust_texture_free(&tx);
	return id;
}

void bust_fe_art_load(bust_fe_art *const art, bust_assets *const assets, bust_renderer *const r, bool const screens)
{
	memset(art, 0, sizeof(*art));
	art->assets = assets;
	/* the font the content extraction wrote (fonts/header and fonts/row, .png and .txt: editable), else cut from the disc now;
	 * after the clear: loaded before it, the font would be wiped and every title and menu row fall back to the plain font */
	char const *const cdir = bust_content_dir();
	if (bust_art_ja()) {
		/* none: its windows are the English sheets' (the Japanese sheets hold other words) */
	} else if (!cdir || !bust_art_font_load(&art->art_font, r, cdir, BUST_ART_FONT_MENU)) {
		bust_art_font_build(&art->art_font, assets, r, BUST_ART_FONT_MENU);
	}
	bust_ascifont_load(&art->font, assets, r);
	{   /* the EXE's strings for the language: one pointer per language in each table */
		static struct { u32 table; size_t off; } const strs[2] = { { 0x80055810u, offsetof(bust_fe_art, push_text) }, { 0x800555c0u, offsetof(bust_fe_art, demo_text) } };
		bust_exe exe;
		if (!bust_edition_get()->lang_tables) {   /* no such strings in the Japanese EXE (its title draws art) */
			snprintf(art->push_text, sizeof art->push_text, "%s", bust_label_raw("title.push_start"));
			snprintf(art->demo_text, sizeof art->demo_text, "%s", bust_label_raw("title.demo"));
		} else if (bust_exe_open(&exe, assets)) {
			for (int k = 0; k < 2; k++) {
				char *out = (char *)art + strs[k].off;
				u32 p = bust_exe_ptr(&exe, strs[k].table + 4u * (u32)bust_lang());
				size_t n = 0;
				while (n + 1 < 40 && bust_exe_has(&exe, p + (u32)n, 1) && bust_exe_u8(&exe, p + (u32)n)) {
					out[n] = (char)bust_exe_u8(&exe, p + (u32)n); n++;
				}
				out[n] = 0;
			}
		}
	}
	art->panel = bust_upload_art(r, assets, "menu_panel", 0, NULL, NULL);
	art->sheet = bust_upload_art(r, assets, "menu_sheet", bust_lang(), NULL, NULL);   /* the language's label sheet */
	bust_gfx_lettering(r, art->sheet);
	art->opt_sheet = bust_fe_load_option_labels(assets, r, NULL);
	bust_gfx_lettering(r, art->opt_sheet);
	/* the section plate: entry 9's texels through entry 10's palette; and the looks' pairs of the same copies */
	{
		char archive[64];
		u32 e[5];
		bust_archive *ar = bust_art_entries("option_plate", archive, sizeof archive, e, 2) == 2 ? bust_assets_archive(assets, archive) : NULL;
		if (ar) {
			art->opt_plate = upload_pair(r, ar, e[0], e[1]);
		}
		int const copies = bust_art_entries("option_page", archive, sizeof archive, e, 5);
		int pair[16];
		int const n = bust_art_ints("option_pairs", pair, BUST_ARRAY_LEN(pair));
		ar = copies > 0 ? bust_assets_archive(assets, archive) : NULL;
		for (int k = 0; ar && k + 1 < n; k += 2) {
			int const t = pair[k], c = pair[k + 1];
			if (t >= 0 && t < copies && c >= 0 && c < copies && !art->opt_pair[t][c]) {
				art->opt_pair[t][c] = upload_pair(r, ar, e[t], e[c]);
			}
		}
	}
	art->icons = bust_hud_art_icon_page(assets, r);
	art->icons_fx = bust_hud_art_fx_page(assets, r);
	art->menu_noise = art_noise(assets, r, "menu_noise");
	if (screens) {
		load_screens(art, assets, r);
	}
}

void bust_fe_art_free(bust_fe_art *const art, bust_renderer *const r)
{
	free_screens(art, r);
	bust_art_font_free(&art->art_font, r);
	if (art->opt_sheet) {
		bust_gfx_free_texture(r, art->opt_sheet);
	}
	if (art->icons_fx) {
		bust_gfx_free_texture(r, art->icons_fx);
	}
	art->icons_fx = 0;
	if (art->icons) {
		bust_gfx_free_texture(r, art->icons);
	}
	bust_ascifont_free(&art->font, r);
	if (art->panel) {
		bust_gfx_free_texture(r, art->panel);
	}
	if (art->sheet) {
		bust_gfx_free_texture(r, art->sheet);
	}
	if (art->opt_plate) {
		bust_gfx_free_texture(r, art->opt_plate);
	}
	for (int k = 0; k < 25; k++) {
		if (art->opt_pair[k / 5][k % 5]) {
			bust_gfx_free_texture(r, art->opt_pair[k / 5][k % 5]);
		}
	}
	if (art->menu_noise) {
		bust_gfx_free_texture(r, art->menu_noise);
	}
	memset(art, 0, sizeof(*art));
}

/* A textured rectangle in console units; `shade` 128 is the texture as it is. */
static void sprite(bust_renderer *const r, u32 const tex, int x, int const y, int const w, int const h, int const tw, int const th, int const shade)
{
	if (!tex) {
		return;
	}
	bust_poly p;
	bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	bust_poly_window(&p, tex, 0, 0, 0, (f32)tw, (f32)th);
	bust_poly_flat(&p, (u8)shade, (u8)shade, (u8)shade, 0xfffe);
	bust_gfx_submit(r, &p);
}

void bust_fe_draw_credit_text(bust_fe_art const *const art, bust_renderer *const r, int x, f32 const y, char const *const text)
{
	if (!art->credit_font) {   /* no disc: the open pixel font (FONTS.md), monospaced at the credits' 10-unit pen */
		if (bust_font_text_available(BUST_TF_PIXEL)) {
			bust_text_log_edge(text, x, x + 10 * (int)strlen(text), bust_gfx_width(r));
			bust_font_text_draw(r, BUST_TF_PIXEL, text, x, (int)lroundf(y), 10, 0xffffffu, 0x000000u);
		}
		return;
	}
	bust_text_log_edge(text, x, x + 10 * (int)strlen(text), bust_gfx_width(r));   /* the pen moves 10 a character */
	for (unsigned char const *t = (unsigned char const *)text; *t; t++) {
		int const c = *t;
		if (c >= 0x20 && c < 0x80) {
			u8 const *g = bust_credit_glyph[c - 0x20];
			if (g[2]) {
				bust_poly p;
				bust_poly_quad(&p, (f32)x, y, (f32)(x + g[2]), y + (f32)g[3]);
				bust_poly_window(&p, art->credit_font, 0, g[0], g[1], (f32)(g[0] + g[2]), (f32)(g[1] + g[3]));
				bust_gfx_submit(r, &p);
				if (c == 'M' || c == 'W') {
					x++;
				}
			}
		} else if (c >= 0xb1 && c <= 0xb5 && art->credit_emblem[c - 0xb1]) {
			/* ending_text_draw: an extra code draws its TexEntry's picture at the pen plus the code's {dx, dy}
			 * (0x8009ef14), palette row 0, opaque, then the pen moves 10 like a letter */
			int k = c - 0xb1, w = art->credit_emblem_w[k], h = art->credit_emblem_h[k];
			int const ex = x + bust_credit_emblem_off[k][0];
			f32 const ey = y + (f32)bust_credit_emblem_off[k][1];
			bust_poly p;
			bust_poly_quad(&p, (f32)ex, ey, (f32)(ex + w), ey + (f32)h);
			bust_poly_window(&p, art->credit_emblem[k], 0, 0, 0, (f32)w, (f32)h);
			bust_gfx_submit(r, &p);
		}
		x += 10;
	}
}

static void fill_blend(bust_renderer *r, int x, int y, int w, int h, u32 rgb, bust_blend blend);

void bust_fe_draw_logo(bust_fe_art const *const art, bust_renderer *const r, int const index, int const fade)
{
	if (index < 0 || index > 4) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	int const oy = bust_gfx_origin_y(r);
	/* NTSC-U's halves are 240 lines (PAL's 256): an NTSC TV shows its 240 lines over the whole picture height, so they fill
	 * the 256-line frame (x 16/15), as the 3D does (camera.c); the art is PAL's moved 8 lines down otherwise
	 * (.claude/docs/decomp/ntsc.md "The art") */
	s16 const *const hx = bust_layv("logo.half_x");
	for (int k = 0; k < 2; k++) {
		sprite(r, art->logo[index * 2 + k], ox + hx[k], oy, 256, 256, 256, art->logo_h[index * 2 + k], 128);
	}
	/* the fade: a 512 x 256 tile over the halves, subtracted (0x800377f8, mode 2) */
	if (fade > 0) {
		fill_blend(r, ox, oy, 0x200, 0x100, (u32)fade * 0x010101u, BUST_BLEND_SUBTRACTIVE);
	}
}

int bust_fe_credit_shade(u32 const ticks)
{
	int const page = BUST_BY_REGION(0x226, 0x294), fade = BUST_BY_REGION(50, 60);   /* NTSC-U: 0x294-tick pages, 60-tick fades */
	int const t = (int)(ticks % (u32)page);
	if (t < fade) {
		return 128 * t / fade;
	}
	if (t >= BUST_BY_REGION(500, 600)) {
		return 128 * (page - t) / fade;
	}
	return 128;
}

void bust_fe_draw_credit_picture(bust_fe_art const *const art, bust_renderer *const r, u32 const ticks)
{
	/* mode 26 (0x8009deb0): the page counter 0x80193160 stops at 12, which draws no picture: past the twelfth page the
	 * screen is the text alone until the song ends (page 11 is held: a wrapping fade would fade the
	 * last picture in and out again to the song's end) */
	u32 const page = ticks / (u32)BUST_BY_REGION(0x226, 0x294);
	if (page > 11) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	s16 const *p = bust_layv("credits.picture");
	sprite(r, art->credit_pic[page], ox + p[0], p[1], p[2], p[3], p[2], p[3], bust_fe_credit_shade(ticks));
}

static void sprite_uvs(bust_renderer *r, u32 tex, int row, int x, int y, int u, int v, int w, int h, bool mirror, int shade);
static void sprite_uvs_th(bust_renderer *r, u32 tex, int row, int x, int y, int u, int v, int w, int h, int th, bool mirror, int shade);

/* The title (ADVER.DBI 0x800ad0f0 / 0x800ad2bc, the real game's packets): the two halves and the copyright strip (TITLE.DFS
 * entry 2: three sprites at y 233) at the fade's brightness sin(0x801a45a6) >> 5; PUSH START BUTTON (the EXE's string
 * 0x80055810[language]) in text font 2, palette 6, centred on x 256 at y 0xa0 while 0x801a45a2 is set and the fade is done. */
static int g_touch_title;   /* a phone or tablet with a touch screen: TOUCH SCREEN (1), or with the controller shown TOUCH
                             * SCREEN OR PRESS START (2), for PUSH START BUTTON */
void bust_fe_set_touch_title(int const mode) { g_touch_title = mode; }
static bool g_title_push_off;   /* a prompt over the title: its PUSH START words are left out */
void bust_fe_set_title_push(bool const on) { g_title_push_off = !on; }

static void draw_title(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int const w)
{
	int shade = bust_sin(f->fade) >> 5;
	s16 const *const hx = bust_layv("title.half_x"), *const ps = bust_layv("title.push");
	int nl;
	s16 const *lg = bust_lay("title.legal", &nl);
	bool const push_on = art->font.tex && f->fade >= BUST_FE_FADE_FULL && f->blink_on && !g_title_push_off;
	char const *const push = !push_on ? "" : g_touch_title ? bust_tr_text(g_touch_title == 2 ? "title.touch_or_start" : "title.touch_screen")
		: art->push_text[0] ? art->push_text : bust_label_raw("title.push_start");
	/* the screen's boxes: the frame; the 512 composition centred in it (C's halving); the picture's halves, the copyright
	 * strip's pieces and the PUSH START words (centred on their x, each half rounded down) floating in it at their places */
	enum { TITLE_BOXES = 24 };
	bust_ui_box box[TITLE_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, TITLE_BOXES);
	int comp = -1, half = -1, legal = -1, words = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "title" }) {
		comp = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = 256, .role = "title.composition" });
		for (int k = 0; k < 2; k++) {
			int const i = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 256, .min_h = 256, .floating = BUST_UI_ON_PARENT, .fx = hx[k],
				.role = "title.picture" });
			half = k ? half : i;
		}
		for (int k = 0; lg && k + 6 <= nl; k += 6) {
			int const i = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = lg[k + 4], .min_h = lg[k + 5], .floating = BUST_UI_ON_PARENT,
				.fx = lg[k], .fy = lg[k + 1], .role = "title.legal" });
			legal = legal < 0 ? i : legal;
		}
		if (push_on) {
			int const pw = bust_ascifont_width(push, 2);
			words = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)pw, .min_h = (s16)bust_ascifont_cell(2),
				.floating = BUST_UI_ON_PARENT, .fx = (s16)(ps[0] - pw / 2), .fy = ps[1], .role = "title.push" });
		}
		bust_ui_close(&t);
	}
	bust_ui_tree_run(&t, 0, 0, w, 256);
	int const ox = box[comp].x;
	for (int k = 0; k < 2; k++) {   /* NTSC-U's 240 lines fill the frame (logos above) */
		sprite(r, art->title[k], box[half + k].x, box[half + k].y, 256, 256, 256, art->title_h, shade);
	}
	/* A wide frame: the picture's edge strips mirrored outward from the composition's edges, darkening as (1 - t)^2 to black
	 * at the frame's edge (the picture's own vignette runs from about 160 in the middle to 40 at its edges; a plain mirror
	 * would brighten again). The fold is TITLE_FOLD columns inside the picture, over its outermost ones: every disc's
	 * picture ends in a dark column and a bright one, which a mirror at the edge itself would show as a line. */
	enum { TITLE_FOLD = 2 };
	int const out = ox + TITLE_FOLD;
	for (int k = 0; ox > 0 && k < out && k + TITLE_FOLD + 4 <= 256; k += 4) {
		int const sw = out - k < 4 ? out - k : 4, tt = 256 - k * 256 / out, sh = shade * tt * tt >> 16;
		/* the picture's own rows (NTSC-U 240) over the frame's 256, as the halves (256 texel rows would read
		 * 16 past NTSC-U's picture) */
		sprite_uvs_th(r, art->title[0], 0, out - k - sw, 0, TITLE_FOLD + k, 0, sw, 256, art->title_h, true, sh);
		sprite_uvs_th(r, art->title[1], 0, ox + 512 - TITLE_FOLD + k, 0, 256 - TITLE_FOLD - k - sw, 0, sw, 256, art->title_h, true, sh);
	}
	/* the copyright strip, on the title picture's scale */
	for (int k = 0, b = legal; lg && k + 6 <= nl; k += 6, b++) {
		sprite_uvs(r, art->title_legal, 0, box[b].x, box[b].y, lg[k + 2], lg[k + 3], lg[k + 4], lg[k + 5], false, shade);
	}
	if (words >= 0) {
		bust_ascifont_draw(&art->font, r, 0, 0, box[words].x, box[words].y, push, 2, 6);
	}
}

static void text_title(bust_frontend const *const f, bust_renderer *const r, int const w)
{
	/* without the title's art or the EXE font (no disc art): the engine's name centred over the static, in the Display face
	 * (font_text.h; the built-in font when the font files are missing) */
	char const *const name = bust_text("tpl.engine_name");
	int const ox = (w - 512) / 2;
	s16 const *const nm = bust_layv("tpl_title.name");
	if (!bust_font_text_available(BUST_TF_DISPLAY)) {   /* the font's name is drawn with the static (bust_fe_draw) */
		bust_tpl_text_centred(r, ox + nm[0], nm[1] + nm[2] / 4, name, 3, BUST_TPL_GOLD, w - 16);
	}
	if (f->fade >= BUST_FE_FADE_FULL && f->blink_on && !g_title_push_off) {
		bust_tpl_text_centred(r, ox + nm[0], bust_lay_i("title.push", 1) + bust_lay_i("tpl_title.push_dy", 0),
			g_touch_title ? bust_tr_text(g_touch_title == 2 ? "title.touch_or_start" : "title.touch_screen") : bust_label("title.push_start"), 2,
			BUST_TPL_TEXT, w - 16);
	}
}

/* A window (u, v, w, h) of a texture at (x, y), palette row `row`, optionally mirrored in x (u runs w..0), at brightness `shade` (128 = as is). */
/* A brightness over everything a screen draws, 0..128 (the 1P select's exit fade, cos(0x801ca838) >> 5). */
static int fe_shade = 0x80;
static bust_blend fe_blend = BUST_BLEND_OPAQUE;   /* the sprites' blend (a Japanese name off the cursor: semi-transparent) */
static u16 fe_depth = 0xfffd;   /* the sprites' and fills' OT depth: behind the text; 0 for a list drawn over a battle */
/* The sprites' and fills' horizontal clip, [fe_clip_x0, fe_clip_x1): the 1P select keeps each side's pieces in its side */
enum {
	FE_CLIP_NONE_X0 = -0x8000,
	FE_CLIP_NONE_X1 = 0x8000,
};
static int fe_clip_x0 = FE_CLIP_NONE_X0, fe_clip_x1 = FE_CLIP_NONE_X1;
static void fe_clip(int x0, int x1) { fe_clip_x0 = x0; fe_clip_x1 = x1; }
static void fe_unclip(void) { fe_clip(FE_CLIP_NONE_X0, FE_CLIP_NONE_X1); }

/* A horizontal run x0..x1 with its texel run ul..ur (either way) cut to the clip; false when nothing is left. */
static bool clip_run(f32 *x0, f32 *x1, f32 *ul, f32 *ur)
{
	f32 const cx0 = (f32)fe_clip_x0, cx1 = (f32)fe_clip_x1, w = *x1 - *x0;
	if (*x1 <= cx0 || *x0 >= cx1 || w <= 0.0f) {
		return false;
	}
	f32 const du = (*ur - *ul) / w;
	if (*x0 < cx0) {
		*ul += (cx0 - *x0) * du; *x0 = cx0;
	}
	if (*x1 > cx1) {
		*ur -= (*x1 - cx1) * du; *x1 = cx1;
	}
	return true;
}

/* As sprite_uvs, the window's `th` texel rows drawn `h` high (a 240-line picture over 256) */
static void sprite_uvs_th(bust_renderer *const r, u32 const tex, int const row, int x, int const y, int const u, int const v, int const w, int const h, int const th, bool const mirror, int shade)
{
	if (!tex || w <= 0 || h <= 0) {
		return;
	}
	shade = shade * fe_shade / 0x80;
	f32 x0 = (f32)x, x1 = (f32)(x + w), ul = (f32)(mirror ? u + w : u), ur = (f32)(mirror ? u : u + w);
	if (!clip_run(&x0, &x1, &ul, &ur)) {
		return;
	}
	bust_poly p;
	bust_poly_quad(&p, x0, (f32)y, x1, (f32)(y + h));
	bust_poly_window(&p, tex, (u32)row, ul, (f32)v, ur, (f32)(v + th));
	bust_poly_flat(&p, (u8)shade, (u8)shade, (u8)shade, fe_depth);
	p.blend = fe_blend;
	bust_gfx_submit(r, &p);
}

static void sprite_uvs(bust_renderer *const r, u32 const tex, int const row, int x, int const y, int const u, int const v, int const w, int const h, bool const mirror, int const shade)
{
	sprite_uvs_th(r, tex, row, x, y, u, v, w, h, h, mirror, shade);
}

static void sprite_uv(bust_renderer *const r, u32 const tex, int const row, int x, int const y, int const u, int const v, int w, int const h, bool const mirror)
{
	sprite_uvs(r, tex, row, x, y, u, v, w, h, mirror, 0x80);
}

/* The GAME page's section plate (Option.tim v 240, 240 x 16, palette row 14: a section without the cursor), `w` wide at
 * (x, y): the 12-px rounded ends as they are, the flat middle (every column of u 12..227 alike) stretched. */
#define PLATE_W bust_lay_i("plate.pill", 2)   /* scripts/data/layout [plate] pill: u v w h end row */

static void plate_pill(bust_fe_art const *const art, bust_renderer *const r, int x, int const y, int w, int const shade)
{
	s16 const *const pp = bust_layv("plate.pill");
	int const pu = pp[0], pv = pp[1], pw = pp[2], ph = pp[3], pe = pp[4], row = pp[5];
	if (w < 2 * pe) {
		w = 2 * pe;
	}
	sprite_uvs(r, art->opt_plate, row, x, y, pu, pv, pe, ph, false, shade);
	sprite_uvs(r, art->opt_plate, row, x + w - pe, y, pu + pw - pe, pv, pe, ph, false, shade);
	for (int mx = x + pe, end = x + w - pe; pw > 2 * pe && mx < end; mx += pw - 2 * pe) {
		int const mw = end - mx < pw - 2 * pe ? end - mx : pw - 2 * pe;
		sprite_uvs(r, art->opt_plate, row, mx, y, pu + pe, pv, mw, ph, false, shade);
	}
}

/* Text in an art font (art_font.h) at (x, y) in palette row `row` and brightness `shade` (0x80 = 1); returns its width. */
static int art_text(bust_art_font const *const f, bust_renderer *const r, int x, int const y, char const *s, int const row, int const shade)
{
	int x0 = x;
	bool prev = false;
	for (; *s; s++) {
		bust_art_glyph const *g = &f->glyph[(u8)*s & 127];
		if (*s == ' ') {
			x += f->space - (prev ? f->overlap : 0); prev = false; continue;
		}
		if (!g->on) {
			continue;
		}
		if (prev) {
			x -= f->overlap;
		}
		sprite_uvs(r, f->tex, row, x, y, g->u, g->v, g->w, g->h, false, shade);
		x += g->w;
		prev = true;
	}
	return x - x0;
}

/* An untextured rectangle in the frame's draw order (the overlays' LineF2 lines are 1-pixel rectangles, ends inclusive). */
static void fill_blend(bust_renderer *r, int x, int y, int w, int h, u32 rgb, bust_blend blend);
static void fill(bust_renderer *const r, int const x, int const y, int const w, int const h, u32 const rgb) { fill_blend(r, x, y, w, h, rgb, BUST_BLEND_OPAQUE); }

static void fill_blend(bust_renderer *const r, int const x, int const y, int const w, int const h, u32 const rgb, bust_blend const blend)
{
	if (w <= 0 || h <= 0) {
		return;
	}
	f32 x0 = (f32)x, x1 = (f32)(x + w), ul = 0.0f, ur = 0.0f;
	if (!clip_run(&x0, &x1, &ul, &ur)) {
		return;
	}
	bust_poly p;
	bust_poly_quad(&p, x0, (f32)y, x1, (f32)(y + h));
	bust_poly_flat(&p, (u8)(((rgb >> 16) & 0xff) * (u32)fe_shade / 0x80), (u8)(((rgb >> 8) & 0xff) * (u32)fe_shade / 0x80),
		(u8)((rgb & 0xff) * (u32)fe_shade / 0x80), fe_depth);
	p.blend = blend;
	bust_gfx_submit(r, &p);
}

/* A 1-pixel outline x0..x1, y0..y1 inclusive (the overlays' two LineF3 polylines: top + right, left + bottom). */
static void outline(bust_renderer *const r, int x0, int const y0, int x1, int const y1, u32 const rgb)
{
	fill(r, x0, y0, x1 - x0 + 1, 1, rgb);
	fill(r, x0, y1, x1 - x0 + 1, 1, rgb);
	fill(r, x0, y0, 1, y1 - y0 + 1, rgb);
	fill(r, x1, y0, 1, y1 - y0 + 1, rgb);
}


/* The main menu's rows and header words (scripts/data/layout [menu]: head_<letter>, row_<letter><item>): windows
 * {x, dy, u, v, w, h} of the language's sheet, the row at y = row0_y + row_pitch i (the header words {x, y, ...} at the
 * header's origin). */
static s16 const *menu_row_of(int const art_row, int *n)
{
	s16 const *const v = bust_layf(n, "menu.row_%c%d", bust_lang_letter() | 0x20, art_row);
	*n = v ? *n / 6 : 0;
	return v;
}

/* the frame's right edge: the end of the row's last window */
static int menu_row_right(s16 const *const d, int n)
{
	int rt = 0;
	for (int k = 0; k < n; k++) {
		if (d[6 * k] + d[6 * k + 4] > rt) {
			rt = d[6 * k] + d[6 * k + 4];
		}
	}
	return rt;
}

bool bust_fe_menu_art(bust_fe_art const *const art) { return art && art->sheet; }

/* The main menu (ADVER.DBI, the real game's packets: .claude/docs/mechanics/FrontEnd.md "The main menu on the real game"), back to front:
 * the noise (0x8009eff4: MODESEL.DFS 2 / 3, the palette by bit 1 of the frame counter), the five rows (0x8009f8a4: every item,
 * an unavailable one at brightness 48; the gold frame round the cursor's row), the header (0x8009f1f8), on the
 * intro's origins (`game/menu_intro`): the header at (0x801a44c8 + shake + sway x, -8 + shake), row i at y 0x801a44ce - 144 +
 * 36 i + shake + sway y. */
static void draw_noise(u32 tex, bust_renderer *r, int x, int y, int w, int h, int u0, int v0, int row, int shade);

/* The centred 512-unit art spread over a wider frame (a widescreen picture shows more to the sides: app/view.h): the noise
 * continues its own texels over the whole width, the 512-wide header band repeats outward by its own mirror pattern, so no
 * black is left beside the screens. A frame no wider than 512 draws them as they were. */
static void draw_noise_wide(u32 const tex, bust_renderer *const r, int const w, int const ox, int const y, int const h, int u0, int const v0, int const row, int const shade)
{
	if (ox <= 0) {
		draw_noise(tex, r, ox, y, 512, h, u0, v0, row, shade); return;
	}
	draw_noise(tex, r, 0, y, w, h, ((u0 - ox) % 128 + 128) & 127, v0, row, shade);
}

/* A header's label (the menu's, ADVER 0x8009f1f8; the 1P select's, 0x800a0044; the versus', SELECT2P 0x8009f83c): bottom-aligned
 * at origin + 0x20 - h on PAL, + 0x23 - h on NTSC-U (0x18 / 0x23 - h for the versus' own origin); with the 18-high English words
 * that is 6 below `hy` on PAL and 9 on NTSC-U, the band 8 lower as well (its origin -8 -> 0, centred) */
#define HEADER_LABEL_DY bust_lay_i("header.label_dy", 0)

/* A layout value the language may have its own of: `<name>_<letter>` (select.head_f, versus.tag_win_i, ...), else `name`. */
static s16 const *lay_lang(char const *const name, int *n)
{
	char k[48];
	snprintf(k, sizeof k, "%s_%c", name, bust_lang_letter() | 0x20);
	s16 const *const v = bust_lay_quiet(k, n);
	return v ? v : bust_lay(name, n);
}

/* A header word's window bottom-aligned on the 18-high words' line (a 23-high one, as French's, starts 5 higher). */
static int head_word_y(int const h) { return HEADER_LABEL_DY + 18 - h; }

/* The emblem's drop below its curtain's edge (0x800a4450, the table 0x800a5850 by cursor slot: scripts/data/layout [select]
 * emblem_dy) */
static int sel_emblem_dy(int const slot) { return bust_lay_i("select.emblem_dy", slot); }

static void draw_band_n(u32 tex, bust_renderer *r, int w, int hx, int hy, bool quarters_only);
static void draw_band(u32 const tex, bust_renderer *const r, int const w, int const hx, int const hy) { draw_band_n(tex, r, w, hx, hy, false); }

/* A sideways slide of the 512 composition on a wider frame. The original's slides start and end where the 512 frame's edge
 * hides the piece (`off_l` on the left, `off_r` on the right of its `home`); on a frame with `ox` more on each side the same
 * slide travels on to that frame's edge in the same time, so a piece neither appears nor stops inside the picture. */
static int slide_wide(int const ox, int const x, int const home, int const off_l, int const off_r)
{
	if (ox <= 0 || x == home) {
		return x;
	}
	int const span = x < home ? home - off_l : off_r - home;
	if (span <= 0) {
		return x;
	}
	return home + (x - home) * (span + ox) / span;
}

/* A header band's slide on a wider frame: the band is one strip as wide as the frame (its pattern run on to both edges,
 * draw_band_n), so it travels the frame's whole width where the 512 one travels 512: gone as the original's is, never a
 * part left standing. */
static int slide_band(int const ox, int const x, int const home, int const off_l, int const off_r)
{
	if (ox <= 0 || x == home) {
		return x;
	}
	int const span = x < home ? home - off_l : off_r - home;
	if (span <= 0) {
		return x;
	}
	return home + (x - home) * (span + 2 * ox) / span;
}

/* `quarters_only`: the composition's four quarters alone (the 1P select on a frame no wider than 512, as the original).
 * Otherwise the band is the frame's width from its place: hx - ox .. hx + 512 + ox (hx the composition's left). */
static void draw_band_n(u32 const tex, bust_renderer *const r, int const w, int const hx, int const hy, bool const quarters_only)
{
	/* the band's quarters from its left (scripts/data/layout [band]: v and mirror each), the pattern running on outward or
	 * its first quarter repeated there */
	s16 const *q = bust_layv("band.quarter"), *const pt = bust_layv("band.pattern");
	bool const repeat = bust_lay_i("band.repeat", 0) != 0;
	int const qw = q[0] > 0 ? q[0] : 128;
	int const ox = w > 512 ? (w - 512) / 2 : 0, b0 = hx - ox, b1 = hx + 512 + ox;
	for (int i = quarters_only ? 0 : -16; i <= (quarters_only ? 3 : w / qw + 16); i++) {
		int const x = hx + qw * i;
		if (x + qw <= 0 || x >= w) {
			continue;
		}
		if (!quarters_only && (x + qw <= b0 || x >= b1)) {
			continue;
		}
		int k = repeat ? ((i % 4) + 4) % 4 : i >= 0 && i < 4 ? i : 0;
		sprite_uv(r, tex, 0, x, hy + q[2], 0, pt[2 * k], qw, q[1], pt[2 * k + 1] != 0);
	}
}

/* A noise rect of the 512 composition carried out to the frame's edge on each side it touches (x <= 0, x + w >= 512),
 * its texels continuing outward. */
static void draw_noise_edge(u32 const tex, bust_renderer *const r, int const fw, int const ox, int const x, int const y, int const w, int const h, int u0, int const v0, int const row, int const shade)
{
	int x0 = ox + x, x1 = ox + x + w;
	if (ox > 0 && x <= 0) {
		x0 = 0;
	}
	if (ox > 0 && x + w >= 511) {
		x1 = fw;   /* the right column ends at 511 (326 + 185) */
	}
	if (x1 <= x0 || h <= 0) {
		return;
	}
	/* the texels anchored to the frame, not to the rect (the port's): rects side by side (the band's strip as it slides
	 * out beside the body's) show one static, with no seam between them */
	draw_noise(tex, r, x0, y, x1 - x0, h, ((u0 - ox + x0) % 128 + 128) & 127, v0, row, shade);
}

/* A collapse's last line shrinking to a dot: `lw` of the 512 composition, the same share of a wider frame's whole width, so
 * the line carries on from the full-width picture that collapsed into it. */
static void draw_tube_line(u32 const tex, bust_renderer *const r, int const fw, int const ox, int const y, int lw, int u0, int const v0, int const row, int const shade)
{
	if (ox > 0) {
		lw = lw * fw / 512;
	}
	if (lw < 1) {
		lw = 1;
	}
	draw_noise(tex, r, (fw - lw) >> 1, y, lw, 1, u0, v0, row, shade);
}

/* The whole title in the headers' cut letters (art_font.h), centred at y 6; false (nothing drawn) without them. */
/* The band title's left edge this frame, from the band's origin (the help button keeps clear of it); -1 none drawn yet. */
static int g_title_left = -1;
static void title_left_at(int x)
{
	if (g_title_left < 0 || x < g_title_left) {
		g_title_left = x;
	}
}

static bool draw_title_font(bust_fe_art const *const art, bust_renderer *const r, int const hx, int const hy, char const *const title)
{
	char t[48];
	snprintf(t, sizeof t, "%s", title);
	size_t const tl = strlen(t);
	/* a closing ? or ! the letters lack is left off rather than the title falling back to the plain font */
	if (tl && (t[tl - 1] == '?' || t[tl - 1] == '!') && art->art_font.tex && !bust_art_font_covers(&art->art_font, t)) {
		t[tl - 1] = 0;
	}
	if (!art->art_font.tex || !bust_art_font_covers(&art->art_font, t)) {
		return false;
	}
	int const tw = bust_art_font_width(&art->art_font, t), x = hx + 256 - tw / 2, y = hy + HEADER_LABEL_DY;
	title_left_at(256 - tw / 2);
	if (bust_ui_add(BUST_UI_TEXT, "title", -1, x, y, x + tw, y + art->art_font.height, 4, BUST_ART_FONT_PAL_TITLE, t)) {
		art_text(&art->art_font, r, x, y, t, BUST_ART_FONT_PAL_TITLE, 0x80);
	}
	return true;
}

/* A list's title in the headers' own lettering, centred at y 6 with the headers' 4-pixel gap; false (nothing drawn) when a
 * word has no art. MENU LETTERING CUSTOM draws every title in the cut letters. */
static bool draw_title_words(bust_fe_art const *const art, bust_renderer *const r, int hx, int const hy, char const *const title)
{
	/* the word windows below are the English sheets': another language's title in the cut letters, the same lettering */
	if (bust_lang() || bust_art_ja()) {
		return draw_title_font(art, r, hx, hy, title);
	}
	if (art->custom_lettering && draw_title_font(art, r, hx, hy, title)) {
		return true;
	}
	/* the words the label sheets hold (scripts/data/layout [title_word]: sheet, u, v, w, swapped palette row) */
	s16 const *w[8];
	int n = 0, total = 0;
	int const gap = bust_lay_i("header.word_gap", 0);
	for (char const *p = title; *p;) {
		while (*p == ' ') {
			p++;
		}
		if (!*p) {
			break;
		}
		char const *e = p;
		while (*e && *e != ' ') {
			e++;
		}
		char name[48];
		snprintf(name, sizeof name, "title_word.%.*s", (int)(e - p), p);
		s16 const *const tw = n < 8 && e - p < 32 ? bust_lay_quiet(name, NULL) : NULL;
		if (!tw || !(tw[0] ? art->opt_sheet : art->sheet)) {
			return draw_title_font(art, r, hx, hy, title);   /* a word the sheets do not hold: the whole title in the cut letters */
		}
		w[n++] = tw;
		total += tw[3] + (n > 1 ? gap : 0);
		p = e;
	}
	if (!n) {
		return false;
	}
	int x = 256 - total / 2;
	title_left_at(x);
	/* recorded as one text, the words' run (the record's font 4: the menus' lettering) */
	if (!bust_ui_add(BUST_UI_TEXT, "title", -1, hx + x, hy + HEADER_LABEL_DY, hx + x + total, hy + HEADER_LABEL_DY + 18, 4, 1, title)) {
		return true;
	}
	for (int k = 0; k < n; k++) {
		sprite_uv(r, w[k][0] ? art->opt_sheet : art->sheet, w[k][4] ? opt_sheet_swapped_row : 1, hx + x, hy + HEADER_LABEL_DY, w[k][1],
			w[k][2], w[k][3], w[k][4] ? 17 : 18, false);
		x += w[k][3] + gap;
	}
	return true;
}

/* Rows past the view at an edge (y, the band's line; `up` its top): a dark gradient from the edge into the list, darker the more
 * is hidden past it (`past` lines) up to the gradient's height, and a chevron at the edge's middle, a target that scrolls by `rows`. scripts/data/layout [list] scroll. */
static void scroll_cue(bust_renderer *const r, int const y, bool const up, int const rows, int const past)
{
	s16 const *const sc = bust_layv("list.scroll");
	int const dark = past >= sc[5] ? sc[4] : sc[4] * past / sc[5];   /* full once the hidden part is the gradient's height */
	int const w = bust_gfx_width(r), y0 = up ? y : y - sc[5], y1 = up ? y + sc[5] : y;
	bust_poly p;
	bust_poly_quad(&p, 0.0f, (f32)y0, (f32)w, (f32)y1);
	bust_poly_flat(&p, 0, 0, 0, fe_depth);
	for (int k = 0; k < 4; k++) {
		if ((k < 2) == up) {   /* the corners at the edge: 0, 1 the top ones */
			p.r[k] = p.g[k] = p.b[k] = (u8)dark;
		}
	}
	p.blend = BUST_BLEND_SUBTRACTIVE;
	bust_gfx_submit(r, &p);
	for (int k = 0; k < sc[1]; k++) {   /* its lines from the widest to the tip, 2 off the edge */
		int const half = sc[0] / 2 - k * (sc[0] / 2) / sc[1], ly = up ? y + 2 + sc[1] - 1 - k : y - 3 - sc[1] + 1 + k;
		fill(r, w / 2 - half, ly, 2 * half, 1, 0xffd040u);
	}
	bust_hit_add(BUST_HIT_SCROLL, rows, w / 2 - sc[2], up ? y : y - sc[3], w / 2 + sc[2], up ? y + sc[3] : y);
}

/* The main menu's rows past the view: the row at that edge fades towards it (over the whole width, so the fade has no sides) and a
 * chevron stands at the edge's middle, its place a target of `kind` (index[0] above, index[1] below). `faded` is false for
 * the cursor's row, which stays bright. y0, y1: the row's lines; `up` the edge above it. scripts/data/layout [list] scroll. */
static void menu_cue(bust_renderer *const r, int const y0, int const y1, bool const up, bool const faded, bust_hit_kind const kind, int const index)
{
	s16 const *const sc = bust_layv("list.scroll");
	int const w = bust_gfx_width(r), edge = up ? y0 : y1;
	if (faded) {
		bust_poly p;
		bust_poly_quad(&p, 0.0f, (f32)y0, (f32)w, (f32)y1);
		bust_poly_flat(&p, 0, 0, 0, fe_depth);
		for (int k = 0; k < 4; k++) {
			if ((k < 2) == up) {   /* the corners at the edge: 0, 1 the top ones */
				p.r[k] = p.g[k] = p.b[k] = (u8)sc[4];
			}
		}
		p.blend = BUST_BLEND_SUBTRACTIVE;
		bust_gfx_submit(r, &p);
	}
	for (int k = 0; k < sc[1]; k++) {   /* its lines from the widest to the tip, at the edge */
		int const half = sc[0] / 2 - k * (sc[0] / 2) / sc[1], y = up ? edge + sc[1] - 1 - k : edge - sc[1] + k;
		fill(r, w / 2 - half, y, 2 * half, 1, 0xffd040u);
	}
	bust_hit_add(kind, index, w / 2 - sc[2], up ? y0 - 2 : y1 - sc[3], w / 2 + sc[2], up ? y0 + sc[3] : y1 + 2);
}

static int menu_layout(bust_frontend const *f, int *first, int *shown, int *row0);
static int bar_top(bust_renderer *r);
static int g_menu_bar_top;   /* the bar's top as the main menu was last drawn; 0 not drawn yet */
static void draw_menu_art(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int const w)
{
	bust_menu_intro drawn;   /* at the drawn time (frontend.h draw_sub) */
	bust_fe_drawn_menu(f, &drawn);
	bust_menu_intro const *const s = &drawn;
	int const ox = (w - 512) / 2, d = s->draw_sub;
	/* the screen's boxes: the frame; the 512 composition centred in it (C's halving, as ox) and shaken, a move after the
	 * layout that carries every piece; the rows a column of pitch-tall rows from the first one's place, the intro's row
	 * slide and sway its move; the header band at its line, its slide (carried on to a wide frame's edge) and sway its move */
	int first = 0, shown = 0, row0 = 0, pitch = 0;
	if (d >= 2 && d <= BUST_MENU_LEAVE_ROWS) {
		g_menu_bar_top = bar_top(r);
		pitch = menu_layout(f, &first, &shown, &row0);
	}
	enum { MENU_BOXES = 4 + BUST_FE_MENU_MAX };
	bust_ui_box box[MENU_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, MENU_BOXES);
	int rows = -1, header = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "menu" }) {
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = 256, .dx = (s16)s->shake_x, .dy = (s16)s->shake_y, .role = "menu.composition" }) {
			rows = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_CONTENT), .dir = BUST_UI_COLUMN, .floating = BUST_UI_ON_PARENT,
				.dy = (s16)(s->rows_y - 4 * BUST_MENU_ROW_PITCH + (row0 - BUST_MENU_ROW0_Y) + s->sway_y), .role = "menu.rows" });
			for (int i = first; i < first + shown; i++) {
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)pitch, .role = "menu.row" });
			}
			bust_ui_close(&t);
			header = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT,
				.dx = (s16)(slide_band(ox, s->header_x, 0, bust_lay_i("menu_intro.header", 1), bust_lay_i("menu_intro.header", 0)) + s->sway_x), .dy = (s16)BUST_MENU_HEADER_DY,
				.role = "menu.header" });
		}
	}
	bust_ui_tree_run(&t, 0, 0, w, 256);
	if (d < BUST_MENU_LEAVE_TUBE_V) {
		draw_noise_wide(art->menu_noise, r, w, ox, 0, 256, s->noise_u, s->noise_v, bust_menu_noise_palette(s), bust_menu_noise_shade(s));
	} else if (d == BUST_MENU_LEAVE_TUBE_V) {
		/* the leave's tube (0x801a44f0 0x400 -> 0x800): h = (0xef sin >> 12) + 1 about y 128, brightening to 255 */
		int const h = (0xef * bust_sin(s->tube) >> 12) + 1;
		draw_noise_wide(art->menu_noise, r, w, ox, (256 - h) >> 1, h, s->noise_u, s->noise_v, bust_menu_noise_palette(s),
			0x80 + (bust_sin(s->tube - 0x400) * 0x7f >> 12));
	} else if (d == BUST_MENU_LEAVE_TUBE_H) {
		/* then the line at y 127 shrinks to a dot: w = (0x1ff sin >> 12) + 1 */
		int const lw = (0x1ff * bust_sin(s->tube) >> 12) + 1;
		draw_tube_line(art->menu_noise, r, w, ox, 127, lw, s->noise_u, s->noise_v, bust_menu_noise_palette(s), 0xff);
	}
	if (d >= 2 && d <= BUST_MENU_LEAVE_ROWS) {
		/* the original's five rows sit 36 apart from y 64; a longer list closes up to fit by y 230, and past nine rows it
		 * scrolls with the cursor; the help box moves them up (menu_layout) */
		int const kx = box[rows].x, ry = box[rows].y;
		for (int i = first + shown - 1; i >= first; i--) {
			bust_fe_row const *row = &f->menu_row[i];
			int const y = box[rows + 1 + i - first].y;
			bool const sel = i == f->menu_cursor && !bust_hit_cursor_hidden() && !bust_hit_under_prompt();   /* the frame is drawn with the rows (from the intro's sub-state 2) */
			/* a row not offered is drawn at 0x30; under the cursor (the 2 player row, which can be chosen to say what it
			 * needs) in the cursor's colours at this shade, between the two */
			enum { MENU_OFF_SEL = 0x68 };
			int l, rt, nparts = 0;
			s16 const *def = NULL, *const fm = bust_layv("menu.frame");
			bust_art_font const *const af = &art->art_font;
			/* the label art's words, by BUST_FE_ITEM_* */
			static char const *const art_label[5] = { "menu.one_player", "menu.two_player", "menu.practice", "menu.options", "menu.dance_view" };
			char const *const al = row->art >= 0 && row->art < 5 ? bust_label_raw(art_label[row->art]) : NULL;   /* labels.bdat */
			bool const lettered = al && art->custom_lettering && af->tex && bust_art_font_covers(af, al);
			if (!lettered && row->art >= 0 && row->art < 5) {
				def = menu_row_of(row->art, &nparts);
			}
			if (lettered) {
				/* MENU LETTERING CUSTOM: the row's words in the cut letters, centred, in the label art's palette rows */
				int const tw = bust_art_font_width(af, al), tx = 256 - tw / 2;
				art_text(af, r, kx + tx, y, al, sel ? BUST_ART_FONT_PAL_ROW_SEL : BUST_ART_FONT_PAL_ROW, row->enabled ? 0x80 : sel ? MENU_OFF_SEL : 0x30);
				l = tx - fm[0];
				rt = tx + tw + fm[0];
			} else if (def && nparts) {
				for (int k = nparts - 1; k >= 0; k--) {
					s16 const *const mp = def + 6 * k;
					sprite_uvs(r, art->sheet, sel ? 6 : 7, kx + mp[0], y + mp[1], mp[2], mp[3], mp[4], mp[5], false, row->enabled ? 0x80 : sel ? MENU_OFF_SEL : 0x30);
				}
				l = def[0] - fm[0];
				rt = menu_row_right(def, nparts) + fm[0];
			} else {
				/* a text row in the menus' font (font 2): palette 0 on the cursor, 1 otherwise, 4 when not offered */
				char const *const txt = bust_tr(row->label[0] || !al ? row->label : al);   /* an art row without its art: its words */
				int const tw = bust_ascifont_width(txt, 2);
				int const tx = 256 - tw / 2;
				bust_ascifont_depth = fe_depth;   /* in the rows' layer, under the header band */
				bust_ascifont_draw(&art->font, r, kx, 0, tx, y + 2, txt, 2, !row->enabled ? (sel ? 1 : 4) : sel ? 0 : 1);
				bust_ascifont_depth = 0;
				l = tx - fm[0];
				rt = tx + tw + fm[0];
			}
			int const fy = y - fm[1], fh = fm[2];
			if (d >= 3 && d < BUST_MENU_WAIT_SOUND) {
				bust_hit_add(BUST_HIT_MENU, i, kx + l - 1, fy, kx + rt + 2, fy + (pitch > fh ? pitch : fh));
			}
			if (sel && row->art >= 0 && row->art < 5) {
				/* the selection frame, round the original's label art only (a text row's cursor is its brighter palette):
				 * two pairs of 1-px gold bars outside the row, and inside them two boxes */
				fill(r, kx + l - 1, fy, 2, fh, 0xffd600u);
				fill(r, kx + rt, fy, 2, fh, 0xffd600u);
				outline(r, kx + l + 1, fy, kx + rt - 1, fy + fh - 1, 0xffd600u);
				outline(r, kx + l + 2, fy + 1, kx + rt - 2, fy + fh - 2, 0xffd600u);
			}
		}
		if (d >= 3 && d < BUST_MENU_WAIT_SOUND) {   /* this list scrolls with its cursor: the chevrons step it */
			int const last = first + shown - 1, up = bust_layv("menu.frame")[1];
			if (first > 0) {
				menu_cue(r, ry - up, ry - up + pitch, true, f->menu_cursor != first, BUST_HIT_PAD, BUST_PAD_UP);
			}
			if (last < f->menu_count - 1) {
				int const y = ry + pitch * (shown - 1) - up;
				menu_cue(r, y, y + pitch, false, f->menu_cursor != last, BUST_HIT_PAD, BUST_PAD_DOWN);
			}
		}
	}
	if (d >= 1 && d <= BUST_MENU_LEAVE_HEADER) {
		int const hx = box[header].x, hy = box[header].y;
		draw_band(art->panel, r, w, hx, hy);
		bust_fe_draw_help_button(art, r, hx, hy);   /* on the band: it slides with it */
		if (f->menu_depth == 0) {
			bool const lettered = art->custom_lettering && draw_title_font(art, r, hx, hy, bust_label_raw("header.mode_select"));
			if (!lettered) {
				int nh;
				s16 const *const hw = bust_layf(&nh, "menu.head_%c", bust_lang_letter() | 0x20);
				for (int k = nh / 6 - 1; hw && k >= 0; k--) {
					title_left_at(hw[6 * k]);
					sprite_uv(r, art->sheet, 1, hx + hw[6 * k], hy + hw[6 * k + 1], hw[6 * k + 2], hw[6 * k + 3], hw[6 * k + 4], hw[6 * k + 5], false);
				}
			}
		} else if (f->menu_title[0] && !draw_title_words(art, r, hx, hy, f->menu_title)) {
			/* a list's own title, in the menus' font on the band, when its words have no label art */
			char const *const mt = bust_tr(f->menu_title);
			s16 const *const tt = bust_layv("header.title");
			title_left_at(tt[2] ? tt[0] : tt[0] - bust_ascifont_width(mt, 2) / 2);
			bust_ascifont_draw(&art->font, r, hx, hy, tt[2] ? tt[0] : tt[0] - bust_ascifont_width(mt, 2) / 2, tt[1], mt, 2, 0);
		}
	}
}

static int g_help_reserve;   /* (defined with the bar below) */
static bool g_bar_room;      /* the touch buttons' bar is under the top menu (bust_fe_set_bar_room) */
void bust_fe_set_bar_room(bool const on) { g_bar_room = on; }

/* The main menu's rows: which are shown, their pitch and the first one's y. */
/* How far a main menu row reaches below its y: a row with the original's label to its cursor frame's foot, a text row to its
 * letters' (layout menu.frame: the frame from y - 5 to y + 23). */
static int row_reach(bust_frontend const *const f, int const i)
{
	s16 const *const mf = bust_layv("menu.frame");
	return f->menu_row[i].art >= 0 ? mf[2] - mf[1] : 2 + bust_ascifont_cell(2);
}

static int menu_layout(bust_frontend const *const f, int *const first, int *shown, int *const row0)
{
	int n = f->menu_count, max_shown = bust_lay_i("menu.rows_max", 0);
	*shown = n < max_shown ? n : max_shown;
	*first = 0;
	*row0 = BUST_MENU_ROW0_Y;
	if (n > max_shown) {
		*first = f->menu_cursor - max_shown / 2;
		if (*first < 0) {
			*first = 0;
		}
		if (*first > n - max_shown) {
			*first = n - max_shown;
		}
	}
	/* the original's: 36 apart from y 64 up to five rows, a longer list closing up to end at y 230. The port's: the last
	 * row's frame (to y + 22) also ends above the help box when it shows */
	int const last = *shown <= 5 ? BUST_MENU_ROW0_Y + BUST_MENU_ROW_PITCH * (*shown - 1) : bust_lay_i("menu.rows_last", 0);
	if (*shown <= 1) {
		return BUST_MENU_ROW_PITCH;
	}
	if (f->menu_depth > 0 || g_bar_room) {
		/* the bar (the help is in it where there is one): the rows spread over the room from the band to the bar, as far
		 * from the band to the first row's cursor frame, and from the last one's to the bar, as the frames are apart, at most
		 * the original's pitch (the main menu and its lists in place) */
		s16 const *const mf = bust_layv("menu.frame");
		int const band_end = bust_lay_i("band.quarter", 1) + bust_lay_i("band.quarter", 2) + BUST_MENU_HEADER_DY;
		int const end = g_menu_bar_top ? g_menu_bar_top : BUST_GFX_HEIGHT - BUST_FE_BAR_H;
		int const least = bust_lay_i("menu.pitch_min", 0);
		int over, room, pitch;
		for (;;) {
			/* a row with the original's label has the gold frame under the cursor, a text row its letters alone */
			over = f->menu_row[*first].art >= 0 ? mf[1] : -2;
			int const under = row_reach(f, *first + *shown - 1);
			room = end - band_end - over - under;
			pitch = (room + 2 * mf[2]) / (*shown + 1);
			if (pitch > BUST_MENU_ROW_PITCH) {
				pitch = BUST_MENU_ROW_PITCH;
			}
			if (pitch * (*shown - 1) > room) {
				pitch = room / (*shown - 1);   /* too many for the gaps: they close up */
			}
			if (pitch >= least || *shown <= 2) {
				break;
			}
			(*shown)--;   /* closer than the least: one row fewer, the list scrolling with its cursor */
			*first = f->menu_cursor - *shown / 2;
			*first = *first > n - *shown ? n - *shown : *first;
			*first = *first < 0 ? 0 : *first;
		}
		*row0 = band_end + (room - pitch * (*shown - 1)) / 2 + over;
		return pitch;
	}
	/* the help box: the rows move up as one, the gap from the band to the first row's frame equal to the one from the
	 * last row's frame to the box (the frame from y - 5 to y + 23; the band ends at 33, the box at 256 - its reserve);
	 * without the box the original's 64. Only when the first row would come nearer than 3 to the band do they close up */
	s16 const *const fm = bust_layv("menu.frame");
	int const band = bust_lay_i("band.quarter", 1) + bust_lay_i("band.quarter", 2) + BUST_MENU_HEADER_DY;
	int const top = band + 3 + fm[1];
	int const block = last - BUST_MENU_ROW0_Y, below = fm[2] - fm[1];   /* the frame's reach under a row's y */
	if (!g_help_reserve) {
		return block / (*shown - 1) < BUST_MENU_ROW_PITCH ? block / (*shown - 1) : BUST_MENU_ROW_PITCH;
	}
	int const box = BUST_GFX_HEIGHT - g_help_reserve;
	int r0 = (box - below - block + band + fm[1] + 1) / 2;
	if (r0 > BUST_MENU_ROW0_Y) {
		r0 = BUST_MENU_ROW0_Y;
	}
	if (r0 >= top) {
		*row0 = r0;
		return block / (*shown - 1) < BUST_MENU_ROW_PITCH ? block / (*shown - 1) : BUST_MENU_ROW_PITCH;
	}
	*row0 = top;
	int const pitch = (box - 3 - below - top) / (*shown - 1);
	return pitch < BUST_MENU_ROW_PITCH ? pitch : BUST_MENU_ROW_PITCH;
}

int bust_fe_menu_layout(bust_frontend const *const f, int *const first, int *shown)
{
	int row0;
	return menu_layout(f, first, shown, &row0);
}

int bust_fe_menu_row0(bust_frontend const *const f)
{
	int first, shown, row0;
	menu_layout(f, &first, &shown, &row0);
	return row0;
}

int bust_fe_menu_bottom(bust_frontend const *const f)
{
	int first, shown, row0;
	int const pitch = menu_layout(f, &first, &shown, &row0);
	return shown > 0 ? row0 + pitch * (shown - 1) + row_reach(f, first + shown - 1) : row0;
}

/* The dancer select (SELECT.DBI; every position below is the overlay's own packet, from its draw functions run on a RAM dump of
 * the real game's idle select: tools/overlay/select_offsets.py, .claude/docs/decomp/overlay_select.md "The layout"). Three columns, each
 * with its own view origin: the left one (0x801ca81c/1e, idle (0, 33)) holds player 1's side (noise, the portrait, the 1P tag, the
 * frame), the centre one (0x801ca824/26, idle (184, 33)) the name list, the right one (0x801ca820/22, idle (326, 33)) the second
 * side's picture. The header's origin is (0x801ca818, 0x801ca81a = -8). The shake (0x801ca80c/0e) moves everything but the
 * intro's noise; sway 0 the header (x), sway 1 the left and right columns, sway 2 the list (y). Coordinates here are the idle
 * ones; `sel_off` adds the frame's offsets. */
/* scripts/data/layout [select]: the list's rows, pieces and names (by the slot's art index: x u v w), the frames, the rail,
 * the portraits */
static s16 const *sel_name(int const art)
{
	static s16 const zero[4];
	int n;
	s16 const *const v = lay_lang("select.names", &n);
	return v && 4 * art + 4 <= n ? v + 4 * art : zero;
}
#define SEL_ROW_Y(i) (bust_lay_i("select.row0_y", 0) + BUST_FE_SEL_PITCH * (i))
/* The port's: the lines the portraits' frames (with their portraits, the 1P tag and the connector's stub) move up so that they
 * end above the touch screen's bottom bar; 0 without it (the original's places). */
static int g_sel_lift;
#define SEL_RAIL_Y (bust_lay_i("select.rail", 4) - g_sel_lift)        /* the connector's stub to the portrait's frame */
#define SEL_PIECE_DY bust_lay_i("select.piece_dy", 0)
#define SEL_SEP_H bust_lay_i("select.piece_sep", 2)
#define SEL_BOTTOM_H bust_lay_i("select.piece_bottom", 2)
#define SEL_PORTRAIT_CY (bust_lay_i("select.portrait", 2) - g_sel_lift)   /* the portrait's centre below the body's top */
#define SEL_FRAME_Y (bust_lay_i("select.frame", 0) - g_sel_lift)         /* the frames' top below the column origin */
enum { SEL_CUT_HIT_MIN = 8 };                                 /* the least height a row cut by the bottom bar takes a tap on */
#define SEL_NAME_MAX bust_lay_i("select.name_text", 1)    /* the widest sheet name; a longer port name is squeezed to it */

typedef struct { int hx, hy, lx, ly, rx, ry, cx, cy; } sel_off;

static sel_off select_offsets(bust_sel_intro const *const s)
{
	sel_off o;
	s16 const *const og = bust_layv("select.origin");   /* the columns' idle origins: left, right, centre */
	o.hx = s->band_w + s->shake_x + s->sway[0];
	o.hy = s->shake_y + bust_lay_i("select.header_dy", 0);
	o.lx = s->list_x[0] - og[0] + s->shake_x;
	o.ly = s->list_y[0] - og[1] + s->shake_y + s->sway[1];
	o.rx = s->list_x[1] - og[2] + s->shake_x;
	o.ry = s->list_y[1] - og[3] + s->shake_y + s->sway[1];
	o.cx = s->centre_x - og[4] + s->shake_x;
	o.cy = s->centre_y - og[5] + s->shake_y + s->sway[2];
	return o;
}

bool bust_fe_screen_art(bust_frontend const *const f, bust_fe_art const *const art)
{
	if (f->screen == BUST_FE_TITLE) {
		return art && art->title[0] && art->font.tex;
	}
	if (f->screen == BUST_FE_MENU) {
		return bust_fe_menu_art(art);
	}
	if (f->screen == BUST_FE_SELECT) {
		return art && art->sel_sheet && f->kind != 0;
	}
	if (f->screen == BUST_FE_VERSUS) {
		return art && art->vs_sheet && art->vs_panel;
	}
	return false;
}

/* The noise (texture window 128 x 128: the texels wrap), split where u or v wraps. */
static void draw_noise(u32 const tex, bust_renderer *const r, int const x, int const y, int const w, int const h, int u0, int const v0, int row, int const shade)
{
	for (int yy = 0; yy < h;) {
		int const v = (v0 + yy) & 127, hh = h - yy < 128 - v ? h - yy : 128 - v;
		for (int xx = 0; xx < w;) {
			int const u = (u0 + xx) & 127, ww = w - xx < 128 - u ? w - xx : 128 - u;
			sprite_uvs(r, tex, row, x + xx, y + yy, u, v, ww, hh, false, shade);
			xx += ww;
		}
		yy += hh;
	}
}

/* The bar's top line in the 512 x 256 compositions' lines (a frame taller than 256 has its bar below them). */
static int bar_top(bust_renderer *const r) { return bust_gfx_view_bottom(r) - BUST_FE_BAR_H - bust_gfx_origin_y(r); }

int bust_fe_sel_rows_above_bar(bust_renderer *const r)
{
	if (!g_bar_room) {
		return 0;
	}
	/* a row's plate and the separator under it; the template's list has the same rows */
	int const reach = SEL_PIECE_DY + bust_lay_i("select.piece_row", 2) + SEL_SEP_H, room = bar_top(r) - reach - bust_lay_i("select.row0_y", 0);
	int const n = room < 0 ? 1 : room / BUST_FE_SEL_PITCH + 1;
	return n < BUST_FE_SEL_SHOWN ? n : BUST_FE_SEL_SHOWN;
}

int bust_fe_sel_end_gap(bust_renderer *const r)
{
	int const shown = bust_fe_sel_rows_above_bar(r);
	if (shown <= 0) {
		return 0;
	}
	int const end = SEL_ROW_Y(shown - 1) + SEL_PIECE_DY + bust_lay_i("select.piece_row", 2) + SEL_SEP_H + SEL_BOTTOM_H;
	int const gap = bar_top(r) - end;
	return gap > 0 && gap < BUST_FE_SEL_PITCH ? gap : 0;
}

bust_fe_sel_zone bust_fe_sel_zone_at(bust_renderer *const r, int x, int const y)
{
	if (y < BUST_SEL_TOP || (g_bar_room && y >= bar_top(r))) {
		return BUST_FE_ZONE_NONE;
	}
	int const l = (bust_gfx_width(r) - 512) / 2 + bust_lay_i("select.list", 0);
	return x < l ? BUST_FE_ZONE_LEFT : x < l + bust_lay_i("select.list", 1) ? BUST_FE_ZONE_LIST : BUST_FE_ZONE_RIGHT;
}

static void draw_select_art_inner(bust_frontend const *f, bust_fe_art const *art, bust_renderer *r, int w);

static void draw_select_art(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int w)
{
	fe_shade = bust_cos(f->sel_intro.exit_fade) >> 5;
	draw_select_art_inner(f, art, r, w);
	fe_shade = 0x80;
}

/* Whether the label sheet has the slot's name (its first ten names, by the slot's art index). */
static bool sel_has_name(int const slot) { int const as = bust_fe_slot_art(slot); return as >= 0 && as < 10; }

/* An unlockable slot's list name (data/dancers select_name, else its code). */
static char const *dancer_select_name(int const id)
{
	bust_char_def const *const d = bust_content_character_id(id);
	if (d && d->select_name[0]) {
		return d->select_name;
	}
	return d && d->name[0] ? d->name : bust_roster_codes[id];
}

static char const *sel_bonus_name(int const slot) { return dancer_select_name(bust_fe_slot_dancer(slot)); }

/* A dancer's author (its file's or its mod's, .claude/docs/engine/CONTENT.md "Mods"), small, ending at the bottom right corner
 * (x, y) of its picture; nothing for a dancer without one (the disc's). */
static void dancer_author(bust_renderer *const r, int const id, int x, int y)
{
	bust_char_def const *const d = bust_content_character_id(id);
	if (!d || !d->author[0]) {
		return;
	}
	int const w = bust_tpl_text_width(d->author, 1);
	bust_gfx_draw_rect(r, x - w - 2, y - 9, w + 3, 10, 0x00101018u);
	bust_tpl_text(r, x - w, y - 8, d->author, 1, BUST_TPL_DIM);
}

/* the authors the art select owes this frame: one a side */
typedef struct { bool on; int id, x, y; } author_mark;
static author_mark g_author_mark[2];

/* A select portrait centred on x, its rows above the curtain's edge cut (0x801ca84c - (y - 33)). With a slide
 * (game/sel_slide.h) the slide's shown slot at its place in the panel starting at panel_x, cut at the panel's edge
 * (0x800a3cac / 0x800a3fbc: 185 in it); the second side's (the port's Free Play opponent) is its mirror image. `reach`: a
 * wide frame's panel stands `reach` off the list, the slide goes on to the list's edge and the portrait fades as it slides
 * (out as it leaves, in as it comes: the port's). */
static void sel_portrait(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int slot, int const cx, int const oy, int const curtain,
	bool const mirror, bust_sel_slide const *sl, int const panel_x, int reach)
{
	if (sl) {
		slot = sl->shown;
	}
	int const as = bust_fe_slot_art(slot);
	if (as < 0 || as >= 14 || !art->sel_portrait[as]) {
		/* no portrait art: a plate with the dancer's name (a dancer the disc's art does not cover) */
		if (slot < 0 || slot >= bust_fe_slot_count()) {
			return;
		}
		s16 const *const pp = bust_layv("select.portrait_plate");
		int const pw = pp[0], ph = pp[1], x0 = cx - pw / 2, y0 = oy + bust_lay_i("select.origin", 1) + SEL_PORTRAIT_CY - ph / 2;
		if (curtain >= SEL_PORTRAIT_CY + ph / 2) {
			return;
		}
		char const *const name = sel_bonus_name(slot);
		int const nw = bust_ascifont_width(name, 2), fit = nw > pw - 8 ? pw - 8 : nw;
		fill(r, x0, y0, pw, ph, 0x101828u);
		outline(r, x0, y0, x0 + pw - 1, y0 + ph - 1, bust_fe_slot_open(f, slot) ? 0x6080c0u : 0x303848u);
		bust_ascifont_draw_sx(&art->font, r, 0, 0, cx - fit / 2, y0 + ph / 2 - 6, name, 2, bust_fe_slot_open(f, slot) ? 6 : 4, nw ? (f32)fit / (f32)nw : 1.0f);
		/* its author, drawn over the polygons once they are (bust_fe_draw_text) */
		g_author_mark[mirror ? 0 : 1] = (author_mark){ true, bust_fe_slot_dancer(slot), x0 + pw - 3, y0 + ph - 3 };
		return;
	}
	int pw = art->sel_portrait_w[as], ph = art->sel_portrait_h[as];
	int px = cx - pw / 2, py = oy + bust_lay_i("select.origin", 1) + SEL_PORTRAIT_CY - ph / 2;
	int vis = pw;   /* the columns shown, from the picture's own side away from the cut */
	if (sl) {
		/* side 0 (mirror): panel-local x; side 1: the same in a frame mirrored about the screen's middle */
		int rest = mirror ? px - panel_x : 512 - (px - panel_x + pw), x;
		bust_sel_slide_place(sl, rest, pw / 2, bust_lay_i("select.portrait_panel", 0) + reach, &x, &vis);
		if (vis <= 0) {
			return;
		}
		px = mirror ? panel_x + x : panel_x + 512 - x - vis;
	}
	int clip = curtain - (SEL_PORTRAIT_CY - ph / 2);
	if (clip < 0) {
		clip = 0;
	}
	if (clip >= ph) {
		return;
	}
	bust_poly p;
	int y0 = py + clip, y1 = py + ph - 1;
	/* the cut removes the picture's low columns (u 0 up): mirrored they are on the right, unmirrored on the left */
	f32 ul = mirror ? (f32)(pw - 1) : (f32)(pw - vis), ur = mirror ? (f32)(pw - vis) : (f32)(pw - 1);
	s32 lit = (bust_fe_slot_open(f, slot) ? 0x80 : 0x20) * fe_shade / 0x80;
	if (!mirror && f->tutorial) {   /* the Tutorial's opponent: half bright while the roulette turns, whole once it has stopped */
		lit = (bust_fe_roulette(f) ? 0x40 : 0x80) * fe_shade / 0x80;
	}
	if (sl && reach > 0 && sl->phase == BUST_SLIDE_OUT) {
		lit = lit * bust_sin(sl->angle + 0x400) >> 12;
	} else if (sl && reach > 0 && sl->phase == BUST_SLIDE_IN) {
		lit = lit * bust_sin(sl->angle) >> 12;
	}
	u8 const shade = (u8)(lit < 0 ? 0 : lit);
	f32 qx0 = (f32)px, qx1 = (f32)(px + vis);
	if (!clip_run(&qx0, &qx1, &ul, &ur)) {
		return;
	}
	bust_poly_quad(&p, qx0, (f32)y0, qx1, (f32)y1);
	bust_poly_window(&p, art->sel_portrait[as], 0, ul, (f32)clip, ur, (f32)(ph - 1));
	bust_poly_flat(&p, shade, shade, shade, 0xfffd);
	bust_gfx_submit(r, &p);
}

/* The port's star (no art): five points round (cx, cy), outer radius `ro`, inner ro * 0.4, as triangles from the centre. */
static void star_icon(bust_renderer *const r, f32 cx, f32 const cy, f32 const ro, u32 const rgb)
{
	f32 px[10], py[10];
	for (int k = 0; k < 10; k++) {
		f32 const a = -1.5707963f + (f32)k * 0.62831853f, rad = k & 1 ? ro * 0.4f : ro;
		px[k] = cx + rad * cosf(a) * 1.5f;   /* a console line shows 1.5 units wide: the star looks round */
		py[k] = cy + rad * sinf(a);
	}
	for (int k = 0; k < 10; k++) {
		bust_poly q;
		memset(&q, 0, sizeof q);
		q.nverts = 3;
		q.double_sided = true;
		q.x[0] = cx; q.y[0] = cy; q.x[1] = px[k]; q.y[1] = py[k]; q.x[2] = px[(k + 1) % 10]; q.y[2] = py[(k + 1) % 10];
		for (int i = 0; i < 3; i++) {
			q.r[i] = (u8)(rgb >> 16); q.g[i] = (u8)(rgb >> 8); q.b[i] = (u8)rgb; q.depth[i] = fe_depth;
		}
		bust_gfx_submit(r, &q);
	}
}

/* A header icon's button (the port's): the bottom bar's pill (`plate_pill`'s pieces), `w` wide and `h` high centred on y (its
 * 16 texel rows stretched), lighter than the bar's (`[select] icon_pill`: the shade live and not, 128 the texels as they are), dimmer while it cannot be
 * pressed, darker while `pressed` in; without the plate's art a dark plate with a light edge. */
static void icon_button(bust_fe_art const *const art, bust_renderer *const r, int x, int y, int w, int const h, bool const live, bool const pressed)
{
	s16 const *const pp = bust_layv("plate.pill"), *const ip = bust_layv("select.icon_pill");
	int const ph = h;
	if (art->opt_plate) {
		int const pu = pp[0], pv = pp[1], pw = pp[2], th = pp[3], pe = pp[4], row = pp[5];
		/* pressed in: the pill itself darker, in its own shape (a box over it showed past its round ends) */
		int const shade = (live ? ip[0] : ip[1]) * (pressed ? 5 : 8) / 8;
		int const y0 = y - h / 2;
		if (w < 2 * pe) {
			w = 2 * pe;
		}
		sprite_uvs_th(r, art->opt_plate, row, x, y0, pu, pv, pe, h, th, false, shade);
		sprite_uvs_th(r, art->opt_plate, row, x + w - pe, y0, pu + pw - pe, pv, pe, h, th, false, shade);
		sprite_uvs_th(r, art->opt_plate, row, x + pe, y0, pu + pe, pv, w - 2 * pe, h, th, false, shade);
		return;
	}
	u32 const k = (u32)fe_shade, p = 0x18 * k / 0x80, c = (live ? 0xa0u : 0x50u) * k / 0x80;
	fill(r, x, y - ph / 2, w, ph, p << 16 | p << 8 | (p + p / 2));
	outline(r, x, y - ph / 2, x + w - 1, y + ph / 2 - 1, c << 16 | c << 8 | c);
}

/* The costume icon (the port's own pixel art, no button art): a T-shirt 18 x 13 at (x, y), its body in rgb, drawn as the
 * page's icons are: a near-black outline round the shape, the body lit on its left edge and the collar, shaded on its right
 * and under the collar, a seam where each sleeve meets the body. */
static void shirt_icon(bust_renderer *const r, int const x, int const y, u32 const rgb)
{
	/* the shape: '#' the shirt, its pixels on the edge (beside one outside it) drawn as the outline */
	static char const shape[13][19] = {
		"....###....###....",
		"..##############..",
		".################.",
		"##################",
		"##################",
		"##################",
		"...############...",
		"...############...",
		"...############...",
		"...############...",
		"...############...",
		"...############...",
		"...############...",
	};
	u32 const cr = rgb >> 16 & 0xff, cg = rgb >> 8 & 0xff, cb = rgb & 0xff;
	u32 const lit = (cr + (255 - cr) / 2) << 16 | (cg + (255 - cg) / 2) << 8 | (cb + (255 - cb) / 2);
	u32 const dark = (cr * 5 / 8) << 16 | (cg * 5 / 8) << 8 | cb * 5 / 8;
	int const H = (int)BUST_ARRAY_LEN(shape), W = 18;
	for (int j = 0; j < H; j++) {
		for (int i = 0; i < W; i++) {
			if (shape[j][i] != '#') {
				continue;
			}
			bool const edge = j == 0 || j == H - 1 || i == 0 || i == W - 1 || shape[j - 1][i] != '#' || shape[j + 1][i] != '#'
				|| shape[j][i - 1] != '#' || shape[j][i + 1] != '#';
			u32 c = rgb;
			if (edge) {
				c = 0x101018u;
			} else if (shape[j][i - 1] != '#' || (j > 0 && shape[j - 1][i] != '#') || (j == 2 && i >= 7 && i <= 10)) {
				c = lit;   /* left and top edges inside the outline, and the collar */
			} else if (shape[j][i + 1] != '#' || shape[j + 1][i] != '#' || (j == 3 && i >= 7 && i <= 10)
				|| ((i == 3 || i == 14) && j >= 2 && j <= 5)) {
				c = dark;   /* right and bottom edges inside it, under the collar, the sleeves' seams */
			}
			fill(r, x + i, y + j, 1, 1, c);
		}
	}
}

/* A select curtain (SELECT entry 5's bottom rows) `c` rows down from y: its halves of width hw from `base`, every other one
 * mirrored (the first, at base, not), wherever they meet [x0, x1). */
static void curtain_cover(bust_renderer *const r, u32 const tex, int base, int y, int const c, int hw, int x0, int x1)
{
	if (c <= 0 || hw <= 0) {
		return;
	}
	int k = (x0 - base) / hw - 1;
	for (int x = base + k * hw; x < x1; k++, x += hw) {
		if (x + hw > x0) {
			sprite_uv(r, tex, 0, x, y, 16, BUST_SEL_BODY_H - c, hw, c, (k & 1) != 0);
		}
	}
}

static void draw_select_art_inner(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int const w)
{
	bust_sel_intro drawn;   /* the curtains, sway and slides at the drawn time (game/frontend.h draw_sub) */
	bust_sel_slide slide[2];
	bust_fe_drawn_select(f, &drawn, slide);
	bust_sel_intro const *const s = &drawn;
	int const ox = (w - 512) / 2, slot = f->slot;
	bool const fp_pick = bust_fe_second_pick(f);
	sel_off o = select_offsets(s);
	g_sel_lift = 0;
	if (g_bar_room) {   /* the frames' last line two above the bar */
		int const over = SEL_FRAME_Y + bust_lay_i("select.frame", 1) + 2 - bar_top(r);
		g_sel_lift = over > 0 ? over : 0;
	}
	{   /* the band's labels and icons slide on to the wide frame's edge */
		int const bw = bust_lay_i("select_intro.band", 0);
		o.hx += slide_band(ox, s->band_w, 0, -bw, bw) - s->band_w;
		/* the confirm's side columns: out by their width on the left, to the 512 edge on the right */
		s16 const *const og = bust_layv("select.origin");
		int const cw = bust_lay_i("select_intro.noise", 0);
		o.lx += slide_wide(ox, s->list_x[0], og[0], og[0] - cw, og[0]) - s->list_x[0];
		o.rx += slide_wide(ox, s->list_x[1], og[2], og[2], 512) - s->list_x[1];
	}
	/* A wide frame: each side's panel (frame, portrait, curtain, emblem) centred in its side, the list's edge to the frame's
	 * edge (half the margin outward); the static and the curtains cover the whole side, the connector's stub reaches the frame */
	int const dl = ox > 0 ? -(ox / 2) : 0, dr = ox > 0 ? ox / 2 : 0;
	/* the screen's boxes: the frame; the 512 composition centred in it (C's halving, as ox) and shaken, a move after the
	 * layout that carries every piece; the header, the two sides and the list at the composition's corner, each one's
	 * slide (carried on to a wide frame's edge) and sway its own move; a side's panel floating in it on a wide frame */
	enum { SEL_BOXES = 8 };
	bust_ui_box box[SEL_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, SEL_BOXES);
	int head = -1, left = -1, lpanel = -1, list = -1, right = -1, rpanel = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "select" }) {
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = 256, .dx = (s16)s->shake_x, .dy = (s16)s->shake_y, .role = "select.composition" }) {
			head = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .dx = (s16)(o.hx - s->shake_x), .dy = (s16)(o.hy - s->shake_y), .role = "select.header" });
			left = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .dx = (s16)(o.lx - s->shake_x), .dy = (s16)(o.ly - s->shake_y), .role = "select.left" });
			lpanel = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = (s16)dl, .role = "select.panel" });
			bust_ui_close(&t);
			list = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .dx = (s16)(o.cx - s->shake_x), .dy = (s16)(o.cy - s->shake_y), .role = "select.list" });
			right = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .dx = (s16)(o.rx - s->shake_x), .dy = (s16)(o.ry - s->shake_y), .role = "select.right" });
			rpanel = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = (s16)dr, .role = "select.panel" });
			bust_ui_close(&t);
		}
	}
	bust_ui_tree_run(&t, 0, 0, w, BUST_GFX_HEIGHT);
	o = (sel_off){ box[head].x, box[head].y, box[left].x, box[left].y, box[right].x, box[right].y, box[list].x, box[list].y };
	int const plx = box[lpanel].x, prx = box[rpanel].x;
	/* The port's: on a wide frame a side whose inner edge has gone past the 4:3 picture's edge dissolves into the static by
	 * the way left to the frame's edge (side_a: 0x80 whole, 0 there; the static's lines over it below). A 4:3 frame never
	 * does. */
	int side_a[2] = { 0x80, 0x80 };
	if (ox > 0) {
		int const in_l = o.lx + bust_lay_i("select.list", 0), in_r = o.rx + bust_lay_i("select.origin", 2);
		if (in_l < ox) {
			side_a[0] = in_l <= 0 ? 0 : in_l * 0x80 / ox;
		}
		if (in_r > ox + 512) {
			side_a[1] = in_r >= w ? 0 : (w - in_r) * 0x80 / ox;
		}
	}
	bust_sel_noise nz;
	bust_sel_intro_noise(s, &nz);
	/* The static behind it all from the band's entrance on (the port's): the band and the columns sliding in, their sway,
	 * the confirm's shake and the columns' bounce open no black edge. The tube's switch-off keeps its black. */
	if (s->sub >= BUST_SEL_INTRO_DONE ? bust_sel_intro_body(s) : s->draw_sub >= 1) {
		draw_noise_wide(art->sel_noise, r, w, ox, 0, BUST_GFX_HEIGHT, s->noise_u, s->noise_v, s->noise, nz.shade);
		/* the black line between the list and the right column stays: its two columns at rest (the list's right edge to the
		 * column's idle origin), at the list's edge and moving with the list; the column sliding away leaves the static */
		int const list_end = bust_lay_i("select.list", 0) + bust_lay_i("select.list", 1), sep_w = bust_lay_i("select.origin", 2) - list_end;
		if (bust_sel_intro_body(s) && sep_w > 0) {
			fill(r, o.cx + list_end, BUST_SEL_TOP, sep_w, BUST_GFX_HEIGHT - BUST_SEL_TOP, 0);
		}
	}
	if (s->confirm == BUST_SEL_CF_COLUMNS && ox > 0 && nz.count >= 2) {
		/* a wide frame's side columns slide further (slide_wide): the static fills what they leave, from the list's edges to
		 * the columns' inner edges as drawn */
		s16 const *const nzl = bust_layv("select_intro.noise");
		int const lx512 = o.lx - ox - s->shake_x + nzl[0], rx512 = o.rx - ox - s->shake_x + bust_lay_i("select.origin", 2);
		nz.r[0].x = (s16)lx512; nz.r[0].w = (s16)(nzl[0] - lx512);
		nz.r[1].x = nzl[1]; nz.r[1].w = (s16)(rx512 - nzl[1]);
	}
	for (int i = 0; i < nz.count; i++) {
		if (s->confirm == BUST_SEL_CF_TUBE_H) {
			draw_tube_line(art->sel_noise, r, w, ox, nz.r[i].y, nz.r[i].w, nz.u, nz.v, nz.noise, nz.shade);
		} else {
			draw_noise_edge(art->sel_noise, r, w, ox, nz.r[i].x, nz.r[i].y, nz.r[i].w, nz.r[i].h, nz.u, nz.v, nz.noise, nz.shade);
		}
	}
	if (bust_sel_intro_body(s)) {
		/* Three columns side by side: player 1's side, the name list, the second side. A side's pieces are cut at the list's
		 * edges (the curtains' sway, a wide frame's repeats), so neither side ever covers the list */
		int const list_l = o.cx + bust_lay_i("select.list", 0), list_r = list_l + bust_lay_i("select.list", 1);
		/* The Japanese select leaves black between its columns and under its 240-line art (body 33..232 here): the port draws
		 * the noise behind the whole body, to the frame's edges */
		if (bust_art_ja()) {
			draw_noise_wide(art->sel_noise, r, w, ox, BUST_SEL_TOP, BUST_GFX_HEIGHT - BUST_SEL_TOP, s->noise_u, s->noise_v, s->noise, 0x80);
		}
		/* 0x800a0864: the left column's noise (player 1's side mode), then the frames: yellow round player 1's portrait, red round the second side's */
		if (bust_sel_side_mode(s)) {
			int const top = bust_lay_i("select.origin", 1), panel = bust_lay_i("select.portrait_panel", 0), rcol = bust_lay_i("select.origin", 2);
			/* each side's static (bust_sel_side_rect: the TV switch-off while its portrait slides out); a wide frame's side is the
			 * column and its margin to the frame's edge, one picture switched off as a whole */
			bool side_drawn[2] = { false, false };
			for (int p = 0; p < 2; p++) {
				if (p == 1 && s->curtain[1] >= BUST_SEL_BODY_H) {
					continue;   /* the port's Free Play: the opened second side */
				}
				int const px = p ? o.rx + rcol : o.lx, py = (p ? o.ry : o.ly) + top;
				int const outer = ox > 0 ? ox : 0;   /* the margin moves with its column (the confirm's slide takes the whole side) */
				int const sx = p ? px : px - outer;
				side_drawn[p] = true;
				bust_sel_rect sr;
				int shade;
				/* the side is a TV of its own: black where its static is switched off, not the static behind the screen */
				if (p) {
					fe_clip(list_r, FE_CLIP_NONE_X1);
				} else {
					fe_clip(FE_CLIP_NONE_X0, list_l);
				}
				if (s->curtain[p] < BUST_SEL_FILL_H) {
					fill(r, sx, py + s->curtain[p], panel + outer, BUST_SEL_FILL_H - s->curtain[p], 0);
				}
				if (!bust_sel_side_rect(s, p, panel + outer, BUST_SEL_FILL_H, s->curtain[p], &sr, &shade)) {
					continue;
				}
				draw_noise(art->sel_noise, r, sx + sr.x, py + sr.y, sr.w, sr.h, ((s->noise_u - (px - sx)) % 128 + 128) & 127, s->noise_v, s->noise, shade);
			}
			fe_unclip();
			/* a wide frame: the noise runs on from a side not drawn above (the 1P select's right picture) to the frame's edge */
			if (ox > 0 && !side_drawn[0]) {
				draw_noise_edge(art->sel_noise, r, w, ox, o.lx - ox, o.ly + top, 0, BUST_SEL_FILL_H, s->noise_u, s->noise_v, s->noise, 0x80);
			}
			if (ox > 0 && !side_drawn[1]) {
				draw_noise_edge(art->sel_noise, r, w, ox, o.rx - ox + 511, o.ry + top, 1, BUST_SEL_FILL_H, s->noise_u + panel, s->noise_v, s->noise, 0x80);
			}
			/* the real select's packets: two LineF3 boxes inside two LineF2 verticals per side */
			s16 const *const fr = bust_layv("select.frame"), *const f1 = bust_layv("select.frame_p1"), *const f2 = bust_layv("select.frame_p2");
			int const fy = SEL_FRAME_Y, fh = fr[1];
			fe_clip(FE_CLIP_NONE_X0, list_l);
			for (int i = 0; i < 2; i++) {
				fill(r, plx + f1[1 - i], o.ly + fy, 1, fh, 0xffff00u);
			}
			outline(r, plx + f1[2], o.ly + fy, plx + f1[3], o.ly + fy + fh - 1, 0xffff00u);
			outline(r, plx + f1[2] + 1, o.ly + fy + 1, plx + f1[3] - 1, o.ly + fy + fh - 2, 0xffff00u);
			fe_clip(list_r, FE_CLIP_NONE_X1);
			for (int i = 0; i < 4; i++) {
				fill(r, prx + f2[i], o.ry + fy, 1, fh, 0xff0000u);
			}
			outline(r, prx + f2[4], o.ry + fy, prx + f2[5], o.ry + fy + fh - 1, 0xff0000u);
			outline(r, prx + f2[4] + 1, o.ry + fy + 1, prx + f2[5] - 1, o.ry + fy + fh - 2, 0xff0000u);
			fe_unclip();
		}
		/* 0x800a1dd8: the name list (drawn bottom up: the ordering table is LIFO), the cursor's connector, the 1P tag */
		/* the port's list scroll: the open unlockable slots follow the ten rows (their names in the menus' font 2, ASCIFONT's face at (64, 40)) */
		int rows[BUST_ROSTER_MAX], nrows = bust_fe_sel_rows(f, rows), sc = f->sel_scroll;
		int const cur = fp_pick ? f->fp_slot : slot, cur_row = bust_fe_sel_row_of(f, cur);
		s16 const *const ls = bust_layv("select.list"), *const pt = bust_layv("select.piece_top"), *const pr = bust_layv("select.piece_row"),
			*const ps = bust_layv("select.piece_sep"), *const pb = bust_layv("select.piece_bottom"), *const clip = bust_layv("select.list_clip");
		int const lx0 = ls[0], lw0 = ls[1], ctop = bust_lay_i("select.origin", 5), name_h = bust_lay_i("select.name_h", 0);
		int const under = g_bar_room ? bar_top(r) : BUST_GFX_HEIGHT;   /* the touch screen's bar's top */
		sprite_uv(r, art->sel_sheet, 2, o.cx + lx0, o.cy + SEL_ROW_Y(nrows - 1) + SEL_PIECE_DY + pr[2] + SEL_SEP_H - sc, pb[0], pb[1], lw0, SEL_BOTTOM_H, false);
		for (int i = nrows - 1; i >= 0; i--) {
			int y = SEL_ROW_Y(i) - sc, sl = rows[i];
			if (y < clip[0] || y > clip[1]) {
				continue;
			}
			if (i > 0) {
				if (SEL_SEP_H) {
					sprite_uv(r, art->sel_sheet, 2, o.cx + lx0, o.cy + y + SEL_PIECE_DY + pr[2], ps[0], ps[1], lw0, SEL_SEP_H, false);
				}
				sprite_uv(r, art->sel_sheet, 2, o.cx + lx0, o.cy + y + SEL_PIECE_DY, pr[0], pr[1], lw0, pr[2], false);
			} else {
				if (SEL_SEP_H) {
					sprite_uv(r, art->sel_sheet, 2, o.cx + lx0, o.cy + ctop + pt[2] - sc, ps[0], ps[1], lw0, SEL_SEP_H, false);
				}
				sprite_uv(r, art->sel_sheet, 2, o.cx + lx0, o.cy + ctop - sc, pt[0], pt[1], lw0, pt[2], false);
			}
			if (bust_sel_intro_done(s) && !s->confirm && i >= f->sel_top) {
				/* the view's rows, and the one cut by the bottom bar by the part above it (a tap brings it into the view) */
				int const shown = bust_fe_sel_shown(f), hy = o.cy + y + SEL_PIECE_DY;
				int end = hy + pr[2] + SEL_SEP_H;
				bool const cut = g_bar_room && i == f->sel_top + shown && under - hy >= SEL_CUT_HIT_MIN;
				if (cut && end > under) {
					end = under;
				}
				if (cut || i < f->sel_top + shown) {
					bust_hit_add(BUST_HIT_SELECT, sl, o.cx + lx0, hy, o.cx + lx0 + lw0, end);
				}
			}
			if (sel_has_name(sl)) {
				s16 const *const nm = sel_name(bust_fe_slot_art(sl));
				if (sl != cur && bust_art_ja()) {
					fe_blend = BUST_BLEND_AVG;
				}
				/* the Dance View: a dancer not cleared yet (not open) in darker letters */
				int const nshade = f->kind == BUST_KIND_DANCE_VIEW && !bust_fe_slot_open(f, sl) ? 0x40 : 0x80;
				sprite_uvs(r, art->sel_sheet, sl == cur ? 0 : 3, o.cx + nm[0], o.cy + y, nm[1], nm[2], nm[3], name_h, false, nshade);
				fe_blend = BUST_BLEND_OPAQUE;
			} else {
				char const *const name = sel_bonus_name(sl);
				int const nw = bust_ascifont_width(name, 2), fit = nw > SEL_NAME_MAX ? SEL_NAME_MAX : nw;
				bust_ascifont_depth = fe_depth;   /* in the sheet's names' layer, fading with the screen */
				bust_ascifont_shade = (u8)fe_shade;
				bust_ascifont_draw_sx(&art->font, r, 0, 0, o.cx + bust_lay_i("select.name_text", 0) - fit / 2, o.cy + y, name, 2, sl == cur ? 0 : art->sel_font_row, nw ? (f32)fit / (f32)nw : 1.0f);
				bust_ascifont_depth = 0;
				bust_ascifont_shade = 0x80;   /* 9 rows as the sheet's names; the sheet's colours: font 2's palette 0 (the sheet's row 0) on the cursor, the copy of its row 3 otherwise */
			}
		}
		/* the cursor's connector: to player 1's portrait, or (the port's Free Play opponent pick) mirrored to the second side's */
		s16 const *const rr = bust_layv("select.rail_rows");
		if (cur_row >= 0 && SEL_ROW_Y(cur_row) - sc >= rr[0] && SEL_ROW_Y(cur_row) - sc < rr[1] && !(g_bar_room && o.cy + SEL_ROW_Y(cur_row) - sc >= under)) {
			u32 const yellow = fp_pick ? 0xff0000u : 0xffff00u;   /* the opponent's pick: the second side's red */
			s16 const *const rl = bust_layv("select.rail"), *const rf = bust_layv("select.rail_fp"), *const bk = bust_layv("select.brackets");
			int const list_x = bust_lay_i("select.list", 0);
			int ly = SEL_ROW_Y(cur_row) - sc, lx, lw, ym = ly + 3;
			if (sel_has_name(cur)) {
				lx = sel_name(bust_fe_slot_art(cur))[0]; lw = sel_name(bust_fe_slot_art(cur))[3];
			} else {
				lw = bust_ascifont_width(sel_bonus_name(cur), 2);
				if (lw > SEL_NAME_MAX) {
					lw = SEL_NAME_MAX;
				}
				lx = bust_lay_i("select.name_text", 0) - lw / 2;
			}
			int const top = ym < SEL_RAIL_Y ? ym : SEL_RAIL_Y, bottom = ym < SEL_RAIL_Y ? SEL_RAIL_Y : ym;
			/* a picked dancer (the confirm, either side's) keeps the boxes round its name alone, no line to its portrait */
			if (!s->confirm && !fp_pick) {
				fill(r, o.lx + rl[0], o.ly + top, rl[1], bottom - top + 1, yellow);    /* the rail */
				fill(r, plx + rl[2], o.ly + SEL_RAIL_Y, rl[3] - dl, 2, yellow);        /* its stub to the portrait's frame */
				fill(r, o.lx + rl[5], o.ly + ym, rl[6], 2, yellow);                    /* the list -> the rail */
				fill(r, o.cx + list_x, o.cy + ym, lx - 3 - list_x + 1, 2, yellow);           /* the name -> the list's edge */
			} else if (!s->confirm) {   /* x' = 511 - x */
				fill(r, o.rx + rf[0], o.ry + top, rl[1], bottom - top + 1, yellow);
				/* the stub ends on the frame's inner line (select.frame_p2's box, one pixel further in than player 1's mirrored) */
				s16 const *const f2 = bust_layv("select.frame_p2");
				fill(r, o.rx + rf[1], o.ry + SEL_RAIL_Y, prx + f2[4] + 2 - (o.rx + rf[1]), 2, yellow);
				fill(r, o.rx + rf[2], o.ry + ym, rl[6], 2, yellow);
				fill(r, o.cx + lx + lw + 6, o.cy + ym, rf[3] - (lx + lw + 6) + 1, 2, yellow);
			}
			fill(r, o.cx + lx + lw + bk[0], o.cy + ly + bk[2], 2, bk[3], yellow);   /* the brackets */
			fill(r, o.cx + lx + bk[1], o.cy + ly + bk[2], 2, bk[3], yellow);
			outline(r, o.cx + lx + bk[1] + 2, o.cy + ly + bk[2], o.cx + lx + lw + bk[0] - 1, o.cy + ly + bk[2] + bk[3] - 1, yellow);   /* the two boxes */
			outline(r, o.cx + lx + bk[1] + 3, o.cy + ly + bk[2] + 1, o.cx + lx + lw + bk[0] - 2, o.cy + ly + bk[2] + bk[3] - 2, yellow);
		}
		/* a dancer who has cleared a run, in the story's select alone (practice and the Dance View have their own marks:
		 * the latter dims who is not open yet), fading with the screen; over the cursor's connector */
		s16 const *const stv = bust_lay_quiet("select.star", NULL);
		for (int i = 0; stv && f->kind == BUST_KIND_LADDER && i < nrows; i++) {
			int const y = SEL_ROW_Y(i) - sc, sl = rows[i];
			if (y < clip[0] || y > clip[1] || (g_bar_room && o.cy + y >= under) || !bust_fe_slot_cleared(f, sl)) {
				continue;
			}
			u32 const c = sl == cur ? 0xffe060u : 0xc09830u;
			u32 const k = (u32)fe_shade;
			star_icon(r, (f32)(o.cx + stv[0]), (f32)(o.cy + y + stv[1]), (f32)stv[2],
				((c >> 16 & 0xff) * k / 0x80) << 16 | ((c >> 8 & 0xff) * k / 0x80) << 8 | (c & 0xff) * k / 0x80);
		}
		/* The port's: the list's column is black under the touch screen's bar (it shows what is behind it), from the list's end
		 * when that is above the bar */
		if (g_bar_room && under < BUST_GFX_HEIGHT) {
			int const end = o.cy + SEL_ROW_Y(nrows - 1) + SEL_PIECE_DY + pr[2] + SEL_SEP_H + SEL_BOTTOM_H - sc, list_top = o.cy + ctop;
			int y0 = end < under ? end : under;
			if (y0 < list_top) {
				y0 = list_top;   /* sliding in from below */
			}
			if (y0 < BUST_GFX_HEIGHT) {
				fill(r, o.cx + lx0, y0, lw0, BUST_GFX_HEIGHT - y0, 0);
			}
		}
		int ntg;
		s16 const *tg = lay_lang("select.tag", &ntg);
		static s16 const tg0[6];
		if (!tg || ntg < 6) {
			tg = tg0;
		}
		fe_clip(FE_CLIP_NONE_X0, list_l);
		sprite_uv(r, art->sel_sheet, 4, plx + tg[0], o.ly + tg[1] - g_sel_lift, tg[2], tg[3], tg[4], tg[5], false);
		/* 0x800a36a0: the cursor dancer's portrait, centred on (96, 142), mirrored; a closed dancer's is dimmed to 32. The
		 * port's Free Play opponent is the same portrait unmirrored on the second side, centred on 511 - 96. */
		s16 const *const pc = bust_layv("select.portrait");
		sel_portrait(f, art, r, slot, plx + pc[0], o.ly, s->curtain[0], true, &slide[0], plx, -dl);
		fe_clip(list_r, FE_CLIP_NONE_X1);
		if (fp_pick) {
			sel_portrait(f, art, r, f->fp_slot, prx + pc[1], o.ry, s->curtain[1], false, &slide[1], prx, dr);
		}
		/* 0x800a4450 (drawn in reverse): the second side's curtain, its picture (shut, 223, in the 1P select: no portrait there);
		 * player 1's curtain (entry 5's bottom rows, its right half mirrored) and the emblem on its edge */
		int const c1 = s->curtain[1], c0 = s->curtain[0];
		/* the port's Free Play: the opponent's emblem rides a plain curtain (player 1's, mirrored), not the logo picture */
		int const as0 = bust_fe_slot_art(slot), as1 = bust_fe_slot_art(f->fp_slot);
		bool const fp_emblem = fp_pick && (c1 < BUST_SEL_BODY_H || s->confirm) && as1 >= 0 && as1 < 14;
		s16 const *const ct = bust_layv("select.curtain"), *const em = bust_layv("select.emblem");
		int const top = bust_lay_i("select.origin", 1), rcol = bust_lay_i("select.origin", 2);
		/* the curtains: a side's halves from its panel's origin, repeated (alternately mirrored) over the whole side on a wide
		 * frame; the second side's picture (shut in the 1P select) centred in it on the same curtain */
		int const lp = plx + s->sway[1], rp = prx + s->sway[1] + rcol;
		/* each side as its column places it: at rest the frame's edge to the list's, sliding out as one in the confirm */
		int const side_l0 = o.lx - ox, side_l1 = o.lx + bust_lay_i("select.list", 0),
			side_r0 = o.rx + rcol, side_r1 = o.rx + ox + 512;   /* from the right column's origin: the black line between it and the list stays */
		/* a wide frame's cover is cut at the right column's origin, not the list's edge: the black line between the two
		 * stays, as on the 512 frame */
		fe_clip(side_r0 > list_r ? side_r0 : list_r, FE_CLIP_NONE_X1);
		/* Free Play's opponent curtain over the whole side as well, on the console's 512 frame too: its sway took the
		 * panel's edge off the side's and the static showed beside it */
		if (fp_emblem) {
			curtain_cover(r, art->sel_curtain, rp, o.ry + top, c1, ct[1], side_r0, side_r1);
		} else {
			/* the curtain over the whole side, under the picture: the sway takes the picture off either edge, and neither
			 * shows the static (the port's) */
			if (c1 > 0) {
				curtain_cover(r, art->sel_curtain, rp, o.ry + top, c1, ct[1], side_r0, side_r1);
			}
			sprite_uv(r, art->sel_right, 0, rp, o.ry + top, 16, (u8)(BUST_SEL_BODY_H - c1), ct[2], c1, false);
		}
		/* the opponent's emblem rides its curtain, and stays once it is shut on the confirm (as player 1's does) */
		if (fp_emblem) {
			sprite_uv(r, art->sel_emblem[as1], 0, prx + s->sway[1] + em[1], o.ry + c1 - (BUST_SEL_BODY_H - sel_emblem_dy(as1)) + top, 0, 0, em[2], em[3], false);
		}
		fe_clip(FE_CLIP_NONE_X0, list_l);
		if (c0 > 0) {
			curtain_cover(r, art->sel_curtain, lp, o.ly + top, c0, ct[1], ox > 0 ? side_l0 : lp, ox > 0 ? side_l1 : lp + 2 * ct[1]);
		}
		if (as0 >= 0 && as0 < 14) {
			sprite_uv(r, art->sel_emblem[as0], 0, lp + em[0], o.ly + c0 - (BUST_SEL_BODY_H - sel_emblem_dy(as0)) + top, 0, 0, em[2], em[3], false);
		}
		/* the fading sides: the static over each one's area in whole lines, more of them as the side goes on (side_a's lost
		 * share of 8, in an interleaved order), its texels the frame's as the static behind. Opaque lines: the hardware
		 * blends only a texel's semi-transparent bit, which the static has not, so a blended crossfade would darken. */
		static u8 const line_order[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
		for (int p = 0; p < 2; p++) {
			if (side_a[p] >= 0x80) {
				continue;
			}
			int const x0 = p ? (side_r0 > list_r ? side_r0 : list_r) : side_l0, x1 = p ? side_r1 : (side_l1 < list_l ? side_l1 : list_l);
			int const a0 = x0 < 0 ? 0 : x0, a1 = x1 > w ? w : x1, y0 = (p ? o.ry : o.ly) + top;
			int const k = (0x80 - side_a[p]) * 8 / 0x80 + 1;   /* lines of 8 replaced: 1 as it passes the edge, 8 at the frame's */
			if (a1 <= a0) {
				continue;
			}
			fe_unclip();
			for (int y = 0; y < BUST_SEL_FILL_H; y++) {
				if (line_order[(y0 + y) & 7] < k) {
					draw_noise(art->sel_noise, r, a0, y0 + y, a1 - a0, 1, ((s->noise_u - ox + a0) % 128 + 128) & 127, (s->noise_v + y0 + y) & 127,
						s->noise, nz.shade);
				}
			}
		}
		fe_unclip();
	}
	if (bust_sel_intro_header(s)) {
		/* 0x800a003c: the band (the two right quarters are the left ones mirrored), then the two labels */
		u32 const band = art->sel_titlebar ? art->sel_titlebar : art->panel;
		draw_band_n(band, r, w, o.hx, o.hy, ox <= 0 && !bust_art_ja());   /* a wide frame: the pattern runs on to both edges */
		int nh;
		s16 const *const hd = lay_lang("select.head", &nh);
		for (int k = 0; hd && k + 5 <= nh; k += 5) {
			sprite_uv(r, art->sel_sheet, 1, o.hx + hd[k], o.hy + head_word_y(hd[k + 4]), hd[k + 1], hd[k + 2], hd[k + 3], hd[k + 4], false);
		}
		/* the port's header icons, right of the title: the mode (the 1P select: the HUD's attack-stock icon, dimmed and
		 * still in Story Mode, lit with its tongue out in Free Play) and player 1's costume (a shirt, and its letter in font 2). Each is pressable: a click or a tap presses L1 (the mode,
		 * while the own dancer is picked), or toggles the costume (the pad's only costume control is SELECT held at the confirm). */
		/* the Japanese band's right quarter is its logo: the icons go under the right column's picture instead, on the
		 * noise the port adds there */
		int ix = o.hx, iy = o.hy;
		if (bust_lay_i("select.icon_place", 0)) {
			ix = o.rx; iy = o.ry + BUST_SEL_TOP + BUST_SEL_BODY_H - 4;
		}
		s16 const *const im = bust_layv("select.icon_mode"), *const ic = bust_layv("select.icon_costume");
		if (g_bar_room && iy + im[6] > bar_top(r)) {
			iy = bar_top(r) - im[6];   /* the Japanese place is under the bar's: above it */
		}
		if (f->kind == BUST_KIND_PRACTICE && art->icons) {
			/* practice's mode: the effects' chick (kyotu10's palette, row 6), whole in the Tutorial and at half brightness
			 * while it is off (the practice itself) */
			icon_button(art, r, ix + im[3], iy + im[7], im[5] - im[3], im[8], f->fp_phase == 0, f->tutorial);
			if (f->tutorial && !art->opt_plate) {
				/* the plain plate pressed in: darker, a shadow line under its top edge and down its left side */
				int const bx = ix + im[3], bw = im[5] - im[3], by = iy + im[7] - im[8] / 2, bh = im[8];
				fill_blend(r, bx + 2, by + 1, bw - 4, bh - 2, 0x505050u, BUST_BLEND_SUBTRACTIVE);
				fill_blend(r, bx + 3, by + 1, bw - 6, 2, 0x404040u, BUST_BLEND_SUBTRACTIVE);
				fill_blend(r, bx + 2, by + 3, 2, bh - 5, 0x404040u, BUST_BLEND_SUBTRACTIVE);
			}
			if (art->icons_fx) {
				/* its 16 x 16 cell drawn 14 x 14 at the button's middle, a line lower while the button is pressed in */
				enum { CHICK = 14 };
				int const cx = ix + (im[3] + im[5]) / 2, cy = iy + im[7] + (f->tutorial ? 1 : 0), shade = (f->tutorial ? 0x80 : 0x40) * fe_shade / 0x80;
				bust_poly p;
				bust_poly_quad(&p, (f32)(cx - CHICK / 2), (f32)(cy - CHICK / 2), (f32)(cx + CHICK / 2), (f32)(cy + CHICK / 2));
				bust_poly_window(&p, art->icons_fx, 6, 0x28, 0x38, 0x38, 0x48);
				bust_poly_flat(&p, (u8)shade, (u8)shade, (u8)shade, fe_depth);
				bust_gfx_submit(r, &p);
			} else {
				sprite_uv(r, art->icons, f->tutorial ? 0xc : 0xd, ix + im[0], iy + im[2], 0x30, 0xf0, 0x16, 0xd, false);
			}
			if (f->fp_phase == 0) {
				bust_hit_add(BUST_HIT_PAD, BUST_PAD_L1, ix + im[3], iy + im[4], ix + im[5], iy + im[6]);
			}
		}
		if (f->kind == BUST_KIND_LADDER && art->icons) {
			icon_button(art, r, ix + im[3], iy + im[7], im[5] - im[3], im[8], f->fp_phase == 0, false);
			if (f->free_play) {
				sprite_uv(r, art->icons, 0xc, ix + im[0], iy + im[1], 0x18, 0xf0, 0x16, 0x10, false);
			} else {
				sprite_uv(r, art->icons, 0xd, ix + im[0], iy + im[2], 0, 0xf0, 0x16, 0xd, false);
			}
			if (f->fp_phase == 0) {
				bust_hit_add(BUST_HIT_PAD, BUST_PAD_L1, ix + im[3], iy + im[4], ix + im[5], iy + im[6]);
			}
		}
		{   /* the costume: the shirt's colour says which (no letter: A and B are pad buttons' names too) */
			bool const cb = bust_fe_costume_shown(f);
			icon_button(art, r, ix + ic[2], iy + ic[6], ic[4] - ic[2], ic[7], true, false);
			shirt_icon(r, ix + ic[0], iy + ic[1], cb ? 0xff60c0u : 0x60c0ffu);
			bust_hit_add(BUST_HIT_COSTUME, 0, ix + ic[2], iy + ic[3], ix + ic[4], iy + ic[5]);
		}
	}
}

/* The versus select (SELECT2P.DBI, the choosing state `0x8009ddac`, run on the real game's RAM at that screen: .claude/docs/decomp/overlay_select.md).
 * Cell c (0..13, row-major, the grid 10 0 2 1 3 4 11 / 12 5 8 6 9 7 13) is 52 x 32 at (26 + 68 * (c % 7), 49 + 42 * (c / 7)): a black plate and, when
 * the dancer is open, its portrait (`ST_SEL.BPE` entries 1..5 for cells 1..5, 6..10 for cells 8..12; the four secret dancers' cells
 * use entries 11..14 in cell order: inferred). Each cell has a frame of two bar pairs 4 px outside it: navy, yellow for player 1's cursor, red for
 * player 2's. */
static int vs_cell_entry(int const c)
{
	static int const entry[14] = { 11, 1, 2, 3, 4, 5, 12, 13, 6, 7, 8, 9, 10, 14 };
	return entry[c];
}

/* A versus cell's x on a wide frame: its flight from and to the 512 frame's hidden places carried on to the frame's edge. */
static int vs_cell_wide_x(bust_vs_intro const *const s, int const ox, int c)
{
	s16 const *const st = bust_layv("vs_intro.start");
	return slide_wide(ox, s->cell_x[c], bust_vs_cell_home_x(c % 7), st[4], st[5]);
}

static int g_bar_right_x;   /* the bar's right button's x this frame (the versus select's leave tags go before it) */

/* A frame round a box `w` wide at x, from y0 to y1 inclusive: the overlay's LineF2 pairs sat 2 px off the box's sides (at
 * x - 4 and x + w + 2), leaving a gap each side; the port's is a 2-px rectangle tight round it. */
static void vs_bars(bust_renderer *const r, int x, int const w, int const y0, int const y1, u32 const rgb)
{
	fill(r, x - 2, y0, 2, y1 - y0 + 1, rgb);
	fill(r, x + w, y0, 2, y1 - y0 + 1, rgb);
	fill(r, x, y0, w, 2, rgb);
	fill(r, x, y1 - 1, w, 2, rgb);
}

/* The versus select's way out: the bar's EXIT button (BACK: a click or a tap is player 1's)
 * with the leave tags after it in the order they went up, P1 yellow and P2 red (the cursors' colours). */
static void vs_exit_bar(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r)
{
	bust_fe_draw_bar_ex(art, r, NULL, bust_text("bar.exit"), BUST_FE_ICON_BACK);
	s16 const *const tg = bust_layv("bar.tags");
	/* the tags (two at most, 18 apart, 14 wide) before the EXIT button on the right edge */
	int x = g_bar_right_x - tg[0] - 18 - 14, y = bust_gfx_view_bottom(r) - BUST_FE_BAR_H / 2 + tg[1];
	/* "P1" / "P2" in a 3 x 5 pixel font at 2x (rows top to bottom, bit 2 the left column), drawn in the polygon pass */
	static u8 const glyph[3][5] = { { 7, 5, 7, 4, 4 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 } };   /* P 1 2 */
	u16 const depth = fe_depth;
	fe_depth = 0;   /* in the bar's 2D layer, after it */
	for (int k = 0; k < 2; k++) {
		int p = f->v_leave_order[k];
		if (p < 0 || p > 1 || !f->v_leave[p]) {
			continue;
		}
		u32 const rgb = p ? 0xff0000u : 0xffff00u;
		int const tx = x + 18 * k;
		for (int g = 0; g < 2; g++) {
			for (int row = 0; row < 5; row++) {
				for (int col = 0; col < 3; col++) {
					if (glyph[g ? 1 + p : 0][row] & (4 >> col)) {
						fill(r, tx + 8 * g + 2 * col, y + 2 * row, 2, 2, rgb);
					}
				}
			}
		}
	}
	fe_depth = depth;
}

/* Whether player 1 is picking the stage: the names and the picture then take the pointer. */
static bool stage_by_pointer(bust_frontend const *const f) { return f->v_phase[0] == 1 && !f->v_leave[0]; }

/* The stage list's position of the stage whose place in the file's list (the disc art's) is `at`; -1 without one offered. */
static int vs_stage_at(bust_frontend const *const f, int const at)
{
	for (int i = 0; i < bust_fe_vs_stage_count(); i++) {
		if (bust_fe_vs_stage_art(i) == at) {
			return bust_fe_vs_stage_open(f, i) ? i : -1;
		}
	}
	return -1;
}

/* The versus select (SELECT2P.DBI, the real game's packets: .claude/docs/decomp/overlay_select.md "The versus select's frames over
 * time"), back to front as its LIFO ordering table draws them, with the intro's origins (`game/vs_intro`), its shake
 * (0x800a34d0 / d2) and sway (0x800a34ea, a per-group multiplier). */
static void draw_versus_art_inner(bust_frontend const *f, bust_fe_art const *art, bust_renderer *r, int w);

static void draw_versus_art(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int const w)
{
	bust_vs_intro drawn;   /* at the drawn time (frontend.h draw_sub) */
	bust_fe_drawn_vs(f, &drawn);
	fe_shade = bust_cos(drawn.leave_fade) >> 5;
	draw_versus_art_inner(f, art, r, w);
	fe_shade = 0x80;
}

static void draw_versus_art_inner(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, int const w)
{
	bust_vs_intro drawn;
	bust_fe_drawn_vs(f, &drawn);
	bust_vs_intro const *s = &drawn;
	int const ox = (w - 512) / 2, sw = s->sway;
	int const d = s->draw_sub;
	s16 const *const vst = bust_layv("vs_intro.start");   /* where the 512 frame hides the header, the name groups and the cells */
	/* the screen's boxes: the frame; the 512 composition centred in it (C's halving, as ox) and shaken, a move after the
	 * layout that carries every piece; each piece floating in the composition at its home, its slide (carried on to a wide
	 * frame's edge) and its sway its own move; a tag on the cell or the picture it marks */
	s16 const *const pn = bust_layv("versus.panel"), *const nms = bust_layv("versus.names"), *const sp = bust_layv("versus.stage_pic"), *const cl = bust_layv("versus.cell");
	int const pitch = bust_lay_i("versus.name_pitch", 0), nh = bust_lay_i("versus.name_h", 0), page0 = f->v_page * BUST_VS_CELLS;
	int on[2];   /* where each player's tag is: the stage picture (-1), a cell of the page, none (-2) */
	for (int p = 0; p < 2; p++) {
		int const c = f->v_cursor[p] - page0;
		on[p] = f->v_leave[p] ? -2 : f->v_picker == p ? -1 : c >= 0 && c < BUST_VS_CELLS ? c : -2;
	}
	enum { VS_BOXES = 64 };
	bust_ui_box box[VS_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, VS_BOXES);
	int group[2], cell[BUST_VS_CELLS], tag[2] = { -1, -1 }, stage, header, head_n = 0;
	s16 const *const hd = lay_lang("versus.head", &head_n);
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "versus" }) {
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = 256, .dx = (s16)s->shake_x, .dy = (s16)s->shake_y, .role = "versus.composition" }) {
			for (int g = 1; g >= 0; g--) {
				int const home = g ? BUST_VS_NAMES_R_X : BUST_VS_NAMES_L_X;
				int const nx = g ? slide_wide(ox, s->names_r_x, BUST_VS_NAMES_R_X, BUST_VS_NAMES_R_X, vst[2]) : slide_wide(ox, s->names_l_x, BUST_VS_NAMES_L_X, vst[1], BUST_VS_NAMES_L_X);
				group[g] = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = (s16)home, .fy = (s16)BUST_VS_NAMES_Y, .dx = (s16)(nx - home + (g ? 2 : -2) * sw),
					.role = "versus.names" });
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = pn[2], .min_h = pn[3], .floating = BUST_UI_ON_PARENT, .fx = pn[0], .fy = pn[1],
					.role = "versus.panel" });
				for (int i = 0; i < 5; i++) {
					s16 const *const n = nms + 4 * (g * 5 + i);
					bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = n[3], .min_h = (s16)nh, .floating = BUST_UI_ON_PARENT, .fx = n[0],
						.fy = (s16)(pitch * i), .role = "versus.name" });
				}
				bust_ui_close(&t);
			}
			stage = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = sp[0], .min_h = sp[1], .floating = BUST_UI_ON_PARENT,
				.fx = (s16)BUST_VS_STAGE_X, .fy = (s16)(s->stage_y + sw), .role = "versus.stage" });
			for (int p = 0; p < 2; p++) {
				if (on[p] == -1) {
					s16 const *const tg = bust_layv("versus.tag_stage");
					tag[p] = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = tg[p], .fy = tg[2], .role = "versus.tag" });
				}
			}
			bust_ui_close(&t);
			for (int c = 0; c < BUST_VS_CELLS; c++) {
				int const home = bust_vs_cell_home_x(c % 7);
				cell[c] = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = cl[0], .min_h = cl[1], .floating = BUST_UI_ON_PARENT, .fx = (s16)home,
					.fy = (s16)bust_vs_cell_y(c), .dx = (s16)(vs_cell_wide_x(s, ox, c) - home + bust_vs_cell_sway(c) * sw), .role = "versus.cell" });
				for (int p = 0; p < 2; p++) {
					if (on[p] == c) {   /* side by side when both are on one cell */
						s16 const *const tg = bust_layv(on[0] == on[1] ? "versus.tag_same" : "versus.tag_cell");
						tag[p] = bust_ui_leaf(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = tg[p], .fy = (s16)(tg[2] + (on[0] == on[1] ? p : 0)), .role = "versus.tag" });
					}
				}
				bust_ui_close(&t);
			}
			header = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fy = (s16)bust_lay_i("versus.header_dy", 0),
				.dx = (s16)(slide_band(ox, s->header_x, 0, -vst[0], vst[0]) + 2 * sw), .role = "versus.header" });
			for (int k = 0; hd && k + 5 <= head_n; k += 5) {
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = hd[k + 3], .min_h = hd[k + 4], .floating = BUST_UI_ON_PARENT, .fx = hd[k],
					.fy = (s16)head_word_y(hd[k + 4]), .role = "versus.head" });
			}
			bust_ui_close(&t);
		}
	}
	bust_ui_tree_run(&t, 0, 0, w, 256);
	if (d < BUST_VS_EXIT_TUBE_V) {
		draw_noise_wide(art->vs_noise, r, w, ox, 0, 256, s->noise_u, s->noise_v, s->noise, d == 0 ? s->bright : 0x80);
	} else if (d == BUST_VS_EXIT_TUBE_V) {
		/* 0x8009ef78: the noise collapses about y 128 (h = (255 cos >> 12) + 1), brightening to 255 */
		int const h = (255 * bust_cos(s->tube) >> 12) + 1;
		draw_noise_wide(art->vs_noise, r, w, ox, (256 - h) >> 1, h, s->noise_u, s->noise_v, s->noise, 0x80 + (bust_sin(s->tube) * 0x7f >> 12));
	} else if (d == BUST_VS_EXIT_TUBE_H) {
		/* 0x8009f298: the line at y 127 shrinks to a dot (w = (512 cos >> 12) + 1) */
		int lw = (512 * bust_cos(s->tube) >> 12) + 1;
		draw_tube_line(art->vs_noise, r, w, ox, 127, lw, s->noise_u, s->noise_v, s->noise, 0xff);
	}
	if (d >= 3 && d <= BUST_VS_EXIT_LAST) {
		/* 0x800a0f60: the corner tags (on the stage group's y: left out by the port: two pad icons with
		 * no use here), the right and left name groups (panel, blue frame, names) */
		for (int g = 1; g >= 0; g--) {
			bust_ui_box const *const gb = &box[group[g]], *const pb = &box[gb->child];
			int const gx = gb->x, gy = gb->y;
			fill(r, pb->x, pb->y, pb->w, pb->h, 0x000000u);
			vs_bars(r, pb->x, pb->w, gy + pn[4], gy + pn[5], 0x0000ffu);   /* tight round the panel (the original's bars at x - 12 / - 11 and + 145 / + 146) */
			for (int i = 4; i >= 0; i--) {
				s16 const *n = nms + 4 * (g * 5 + i);
				bust_ui_box const *const nb = &box[gb->child + 1 + i];
				if (bust_art_ja()) {
					fe_blend = BUST_BLEND_AVG;
				}
				sprite_uv(r, art->vs_sheet, 0, nb->x, nb->y, n[1], n[2], n[3], nh, false);
				fe_blend = BUST_BLEND_OPAQUE;
			}
			/* the port's: the panel's free sixth row, the stages past the sheet's ten names (KAPO's on the left, ROBO's on the
			 * right) by their dancer's name in the menus' font, while the picker offers them */
			int const sixth = vs_stage_at(f, 10 + g), shown = bust_fe_vs_stage_art(f->v_stage);
			int mark_x = 0, mark_w = 0, mark_row = -1;   /* the name of the stage shown */
			if (shown >= 5 * g && shown < 5 * g + 5) {
				s16 const *const n = nms + 4 * shown;
				mark_x = n[0]; mark_w = n[3]; mark_row = shown - 5 * g;
			}
			if (sixth >= 0) {
				s16 const *const ex = bust_layv("versus.name_extra");
				int const owner = bust_stage_dancer(bust_fe_vs_stage_id(sixth));
				char const *const name = owner >= 0 ? dancer_select_name(owner) : bust_stage_code(bust_fe_vs_stage_id(sixth));
				int const nw = bust_ascifont_width(name, 2), fit = nw > ex[1] ? ex[1] : nw;
				if (shown == 10 + g) {
					mark_x = ex[0] - fit / 2; mark_w = fit; mark_row = 5;
				}
				bust_ascifont_depth = fe_depth;
				bust_ascifont_shade = (u8)fe_shade;
				bust_ascifont_draw_sx(&art->font, r, 0, 0, gx + ex[0] - fit / 2, gy + pitch * 5, name, 2, 0, nw ? (f32)fit / (f32)nw : 1.0f);
				bust_ascifont_depth = 0;
				bust_ascifont_shade = 0x80;
			}
			/* the stage shown has its name framed as its picture is, in the colour of the player who picks the stage */
			if (mark_row >= 0 && f->v_picker >= 0) {
				int const my = gy + pitch * mark_row, pad = bust_lay_i("versus.name_mark", 0);
				vs_bars(r, gx + mark_x - pad, mark_w + 2 * pad, my + bust_lay_i("versus.name_mark", 1), my + bust_lay_i("versus.name_mark", 2), bust_fe_vs_stage_frame_rgb(f));
			}
			/* a name is its dancer's stage: tapped or clicked, the picker goes to it */
			for (int i = 0; i < 6 && d < BUST_VS_EXIT_SHAKE && stage_by_pointer(f); i++) {
				int const at = vs_stage_at(f, i < 5 ? 5 * g + i : 10 + g), y0 = gy + pitch * i - 2;
				if (at >= 0) {
					bust_hit_add(BUST_HIT_STAGE, at, gx + pn[0], y0, gx + pn[0] + pn[2], y0 + pitch);
				}
			}
		}
		/* 0x800a0bd8: the stage's picture and its frame (blue, or the picker's colour) */
		int si = bust_fe_vs_stage_art(f->v_stage);
		if (si > 10) {
			si = -1;   /* past the disc's eleven pictures (ROBO's stage, which its picker never offers): the name's plate */
		}
		int const sx = box[stage].x, sy = box[stage].y;
		s16 const *const st = bust_layv("versus.stage_text");
		vs_bars(r, sx, sp[0], sy + sp[2], sy + sp[3], bust_fe_vs_stage_frame_rgb(f));
		if (d >= 3 && d < BUST_VS_EXIT_SHAKE && stage_by_pointer(f)) {
			bust_hit_add(BUST_HIT_SWIPE, 0, sx, sy, sx + sp[0], sy + sp[1]);
		}
		u32 const own_pic = si < 0 || !art->vs_stage[si] ? custom_stage_picture(r, bust_fe_vs_stage_id(f->v_stage)) : 0;
		if (own_pic) {   /* a custom stage's `select_image`, scaled into the picture's frame */
			bust_poly q;
			bust_poly_quad(&q, (f32)sx, (f32)sy, (f32)(sx + sp[0]), (f32)(sy + sp[1]));
			bust_poly_window(&q, own_pic, 0, 0.0f, 0.0f, (f32)g_custom_pic_w[bust_fe_vs_stage_id(f->v_stage)], (f32)g_custom_pic_h[bust_fe_vs_stage_id(f->v_stage)]);
			bust_poly_flat(&q, 0x80, 0x80, 0x80, fe_depth);
			bust_gfx_submit(r, &q);
		} else if (si < 0 || !art->vs_stage[si]) {   /* no picture (a custom slot, a stage the list does not name or the disc does not picture): its name, else its dancer's, on black in the menus' font */
			bust_stage_def const *const cd = bust_content_stage(bust_fe_vs_stage_id(f->v_stage));
			int const owner = bust_stage_dancer(bust_fe_vs_stage_id(f->v_stage));
			char const *const name = cd && cd->name[0] ? cd->name : owner >= 0 ? dancer_select_name(owner) : cd ? cd->code : "";
			fill(r, sx, sy, sp[0], sp[1], 0x000000u);
			bust_ascifont_draw(&art->font, r, 0, 0, sx + st[0] - bust_ascifont_width(name, 2) / 2, sy + st[1], name, 2, 0);
		} else {
			sprite_uv(r, art->vs_stage[si], 0, sx, sy, 0, 0, sp[0], sp[1], false);   /* the picture per stage position (inferred) */
		}
	}
	if (d >= 2 && d <= BUST_VS_EXIT_LAST) {
		/* 0x800a0674: the cells (black backing, navy frame, the portrait of an open dancer), then the cursors' frames */
		/* the port's: a roster past 14 dancers shows the grid a page of 14 at a time (f->v_page); a cell is drawn at its place on
		 * the page, a cursor on another page is not drawn */
		s16 const *const ch = bust_layv("versus.cell_hit"), *const ctx = bust_layv("versus.cell_text");
		for (int c = BUST_VS_CELLS - 1; c >= 0; c--) {
			int const x = box[cell[c]].x, y = box[cell[c]].y;
			int const gc = page0 + c, ca = bust_fe_vs_cell_art(gc);
			if (gc >= bust_fe_vs_cell_count()) {
				continue;
			}
			fill(r, x, y, cl[0], cl[1], 0x000000u);
			vs_bars(r, x, cl[0], y + cl[2], y + cl[3], 0x000080u);
			if (bust_fe_vs_cell_open(f, gc)) {
				if (ca >= 0 && ca < 14 && art->vs_cell[vs_cell_entry(ca) - 1]) {
					sprite_uv(r, art->vs_cell[vs_cell_entry(ca) - 1], 0, x, y, 0, 0, cl[0], cl[1], false);
				} else {   /* no cell art: the dancer's name */
					bust_char_def const *const cd = bust_content_character_id(bust_fe_vs_cell_dancer(gc));
					char const *const name = cd && cd->name[0] ? cd->name : bust_roster_codes[bust_fe_vs_cell_dancer(gc)];
					int const nw = bust_ascifont_width(name, 1), fit = nw > ctx[2] ? ctx[2] : nw;
					fill(r, x, y, cl[0], cl[1], 0x101828u);
					bust_ascifont_draw_sx(&art->font, r, 0, 0, x + ctx[0] - fit / 2, y + ctx[1], name, 1, 0, nw ? (f32)fit / (f32)nw : 1.0f);
				}
			}
			if (d >= 3 && d < BUST_VS_EXIT_SHAKE) {
				bust_hit_add(BUST_HIT_VERSUS, gc, x + ch[0], y + ch[1], x + ch[2], y + ch[3]);
			}
		}
		for (int p = 1; p >= 0; p--) {
			int c = f->v_cursor[p] - page0;
			if (c < 0 || c >= BUST_VS_CELLS || f->v_leave[p]) {
				continue;   /* a leave tag up: no highlight */
			}
			u32 const v = (u32)bust_fe_vs_cursor_shade(f, p);
			int const x = box[cell[c]].x, y = box[cell[c]].y;
			vs_bars(r, x, cl[0], y + cl[2], y + cl[3], p ? v << 16 : (v << 16) | (v << 8));
		}
		/* 0x800a0178: the P1 / P2 tags over their cursor's cell (side by side when both are on one cell), the stage picker's
		 * over the stage picture (0x800a3515; seen on the real game's exit frames) */
		for (int p = 1; p >= 0; p--) {
			if (tag[p] < 0) {
				continue;   /* left, or on another page */
			}
			int const tx = box[tag[p]].x, ty = box[tag[p]].y;
			int ntw;   /* u for P1, u for P2, v, w h, and P2's own v when it differs */
			s16 const *const tw = lay_lang("versus.tag_win", &ntw);
			if (tw && ntw >= 5) {
				sprite_uv(r, art->vs_sheet, p ? 9 : 8, tx, ty, tw[p], p && ntw >= 6 ? tw[5] : tw[2], tw[3], tw[4], false);
			}
		}
	}
	if (d >= 1 && d <= BUST_VS_EXIT_HEADER) {
		/* 0x8009f83c: the header band (the two right quarters mirrored) and the label */
		int const hx = box[header].x, hy = box[header].y;
		draw_band(art->vs_panel, r, w, hx, hy);
		for (int k = 0, b = box[header].child; hd && k + 5 <= head_n; k += 5, b = box[b].next) {
			sprite_uv(r, art->vs_sheet, 1, box[b].x, box[b].y, hd[k + 1], hd[k + 2], hd[k + 3], hd[k + 4], false);
		}
		if (d >= 3 && d < BUST_VS_EXIT_SHAKE) {
			vs_exit_bar(f, art, r);
		}
	}
}

static void draw_panel(bust_fe_art const *const art, bust_renderer *const r, int const w, int const h)
{
	/* from the visible top (a view taller than 256 starts above 0), the tiles on the composition's grid */
	int const top = bust_gfx_view_top(r), bottom = bust_gfx_view_bottom(r) > h ? bust_gfx_view_bottom(r) : h;
	for (int y = top < 0 ? -((-top + 81) / 82) * 82 : 0; y < bottom; y += 82) {
		for (int x = 0; x < w; x += 128) {
			sprite(r, art->panel, x, y, 128, 82, 128, 82, 96);
		}
	}
}

/* The template screens (app/template.h): the front end's layouts in flat rectangles and the built-in font, drawn when a
 * screen's art is missing (bust_fe_screen_art false). The words are the label table's (data/labels.bdat). */
static char const *menu_row_label(bust_fe_row const *row)
{
	if (row->art < 0 || row->art >= 5) {
		return row->label;
	}
	if (row->art == 0 || row->art == 1) {
		return bust_label(row->art ? "menu.two_player" : "menu.one_player");
	}
	return bust_label(row->art == 2 ? "menu.practice" : row->art == 3 ? "menu.options" : "menu.dance_view");
}

static char const *kind_title(int const kind)
{
	return kind == BUST_KIND_PRACTICE ? bust_label("menu.practice") : kind == BUST_KIND_DANCE_VIEW ? bust_label("menu.dance_view") : bust_label("header.character_full");
}

static char const *dancer_text(int const id)
{
	bust_char_def const *const d = bust_content_character_id(id);
	return d && d->name[0] ? d->name : bust_roster_codes[id];
}

bool bust_fe_dancer_card_open(bust_frontend const *const f, int const index)
{
	if (index < 0 || index >= bust_fe_slot_count()) {
		return false;
	}
	bust_frontend as_story = *f;
	as_story.kind = BUST_KIND_LADDER;
	return bust_fe_slot_open(&as_story, index);
}

void bust_fe_draw_dancer_card(bust_fe_art const *const art, bust_renderer *const r, bust_frontend const *const f, int const index, int const x, int const y,
	int const w, int const h)
{
	if (index < 0 || index >= bust_fe_slot_count()) {
		return;
	}
	/* open as the story's select has it (the Dance View's rule would close the dancers not cleared yet) */
	bust_frontend as_story = *f;
	as_story.kind = BUST_KIND_LADDER;
	bool const open = bust_fe_slot_open(&as_story, index);
	int const as = bust_fe_slot_art(index), id = bust_fe_slot_dancer(index), ph = h - 11;
	u16 const depth = fe_depth;
	fe_depth = 0;   /* the 2D layer: over the manual's sheet */
	fill(r, x, y, w, ph, 0x101018u);
	outline(r, x, y, x + w - 1, y + ph - 1, open ? 0x405a90u : 0x282c38u);
	if (open && as >= 0 && as < 14 && art->sel_portrait[as] && art->sel_portrait_h[as] > 0) {
		/* the portrait's middle band, as wide as the card allows at the card's height */
		int const tw = art->sel_portrait_w[as], th = art->sel_portrait_h[as];
		int dh = ph - 2, dw = tw * dh / th;
		if (dw > w - 2) {
			dw = w - 2;
		}
		f32 const uw = (f32)dw * (f32)th / (f32)dh, u0 = ((f32)tw - uw) / 2.0f;
		bust_poly p;
		bust_poly_quad(&p, (f32)(x + (w - dw) / 2), (f32)(y + 1), (f32)(x + (w - dw) / 2 + dw), (f32)(y + 1 + dh));
		bust_poly_window(&p, art->sel_portrait[as], 0, u0, 0.0f, u0 + uw, (f32)th);
		bust_gfx_submit(r, &p);
	}
	fe_depth = depth;
	char const *const name = open ? dancer_text(id) : "?????";
	int const nw = bust_ui_text_width(name);
	bust_ui_text(r, x + (w - nw) / 2, y + ph + 2, name, open ? 0xf0f0f0u : 0x808080u);
}

static void text_menu(bust_frontend const *f, bust_renderer *const r, int const w, int const h)
{
	char const *const title = bust_label("header.mode_select");
	/* the main menu's intro and leave (game/menu_intro.h) move the template as they move the art: the header in from the right
	 * and out to the left, the rows down from above and back up (the lists past it open in place) */
	bust_menu_intro mdrawn;
	bust_fe_drawn_menu(f, &mdrawn);
	bust_menu_intro const *const mi = &mdrawn;
	bool const slide = f->menu_depth == 0;
	int const hdx = slide ? mi->header_x * w / 512 : 0, rdy = slide ? mi->rows_y - BUST_MENU_ROWS_END : 0;
	bust_tpl_header_at(r, w, hdx, f->menu_depth > 0 && f->menu_title[0] ? f->menu_title : title);
	s16 const *const pt = bust_layv("tpl_menu.pitch"), *const tp = bust_layv("tpl_menu.top");
	int const rw = bust_lay_i("tpl_menu.row", 0), inset = bust_lay_i("tpl_menu.inset", 0);
	int const pitch = f->menu_count > pt[2] ? pt[1] : pt[0];
	int y = tp[0] + (h - 64 - f->menu_count * pitch) / 2;
	if (y < tp[1]) {
		y = tp[1];
	}
	if (slide && mi->draw_sub < 2) {
		return;   /* the rows are not in yet (the noise, then the header) */
	}
	/* the rows a column of pitch-tall rows centred in the frame (MIDDLE: w / 2 - rw / 2) from y, the intro's slide its move;
	 * each row's frame (its target) the pitch less the inset */
	enum { TPL_MENU_BOXES = 2 + 2 * BUST_FE_MENU_MAX };
	bust_ui_box box[TPL_MENU_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, TPL_MENU_BOXES);
	int rows = -1;
	BUST_UI_BOX(&t, { .role = "menu" }) {
		rows = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_CONTENT), .min_w = (s16)rw, .dir = BUST_UI_COLUMN, .floating = BUST_UI_ON_PARENT,
			.anchor = BUST_UI_ANCHOR(1, 0), .fy = (s16)y, .dy = (s16)rdy, .role = "menu.rows" });
		for (int i = 0; i < f->menu_count; i++) {
			BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)pitch, .role = "menu.row" }) {
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)(pitch - inset), .role = "menu.frame" });
			}
		}
		bust_ui_close(&t);
	}
	bust_ui_tree_run(&t, 0, 0, w, h);
	for (int i = 0, b = box[rows].child; i < f->menu_count; i++, b = box[b].next) {
		bust_fe_row const *row = &f->menu_row[i];
		bool const on = i == f->menu_cursor;
		bust_ui_box const *const fr = &box[box[b].child];
		bust_tpl_frame(r, fr->x, fr->y, fr->w, fr->h, on ? BUST_TPL_PLATE_ON : BUST_TPL_PLATE, on ? BUST_TPL_GOLD : BUST_TPL_STROKE, on ? 2 : 1);
		bust_tpl_text_centred(r, w / 2, fr->y + (fr->h - 14) / 2, menu_row_label(row), 2, !row->enabled ? BUST_TPL_DIM : on ? BUST_TPL_GOLD : BUST_TPL_TEXT,
			bust_lay_i("tpl_menu.text_w", 0));
		bust_hit_add(BUST_HIT_MENU, i, fr->x, fr->y, fr->x + fr->w, fr->y + fr->h);
	}
}

static void text_select(bust_frontend const *f, bust_renderer *const r, int const w)
{
	/* the 1P select without its art: the game's layout, generated cards in place of the
	 * portraits, the names in the middle at the game's places with its highlight (the brackets and two boxes, the rail) */
	bool const fp_pick = bust_fe_second_pick(f);
	/* the intro's slide and the confirm's (game/select_intro.h, as the art moves: the columns in from above, the names from
	 * below, out sideways on a pick, the header after them), without the shake */
	bust_sel_intro drawn;
	bust_sel_slide slide[2];
	bust_fe_drawn_select(f, &drawn, slide);
	bust_sel_intro const *const si = &drawn;
	if (!bust_sel_intro_header(si)) {
		return;
	}
	s16 const *const og = bust_layv("select.origin");
	bust_tpl_header_at(r, w, si->band_w * w / 512, kind_title(f->kind));
	if (!bust_sel_intro_body(si)) {
		return;
	}
	int const id = bust_fe_slot_dancer(f->slot);
	bool const has = bust_fe_slot_count() > 0;
	s16 const *const lf = bust_layv("tpl_select.left"), *const tg = bust_layv("tpl_select.tag"), *const lt = bust_layv("tpl_select.left_text");
	s16 const *const rf = bust_layv("tpl_select.right"), *const rt = bust_layv("tpl_select.right_text");
	int const tw = bust_lay_i("tpl_select.text_w", 0);
	int rows[BUST_ROSTER_MAX], nrows = bust_fe_sel_rows(f, rows);
	s16 const *const ls = bust_layv("tpl_select.list");
	/* the screen's boxes: the 512 composition centred in the frame (C's halving); the two sides and the names' column floating
	 * at their places in it as the intro moves them, each side's card in it; the names a column of rows a pitch apart from
	 * the list's first line, each name's strip (3 either side) centred on the list's middle, the name in it and its target
	 * (5 further either side, from 2 above the strip, a pitch high) */
	enum { TPL_SEL_BOXES = 8 + 4 * BUST_ROSTER_MAX };
	bust_ui_box box[TPL_SEL_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, TPL_SEL_BOXES);
	int left = -1, lcard = -1, right = -1, rcard = -1, centre = -1, names = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "select" }) {
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = BUST_GFX_HEIGHT, .role = "select.composition" }) {
			left = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = (s16)(si->list_x[0] - og[0]), .fy = (s16)(si->list_y[0] - og[1]), .role = "select.left" });
			lcard = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = lf[2], .min_h = lf[3], .floating = BUST_UI_ON_PARENT,
				.fx = lf[0], .fy = lf[1], .role = "select.card" });
			bust_ui_close(&t);
			right = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = (s16)(si->list_x[1] - og[2]), .fy = (s16)(si->list_y[1] - og[3]), .role = "select.right" });
			rcard = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = rf[2], .min_h = rf[3], .floating = BUST_UI_ON_PARENT,
				.fx = rf[0], .fy = rf[1], .role = "select.card" });
			bust_ui_close(&t);
			centre = bust_ui_open(&t, (bust_ui_box){ .floating = BUST_UI_ON_PARENT, .fx = (s16)(si->centre_x - og[4]), .fy = (s16)(si->centre_y - og[5]), .role = "select.list" });
			names = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_CONTENT), .min_w = (s16)(2 * ls[0]), .dir = BUST_UI_COLUMN,
				.floating = BUST_UI_ON_PARENT, .fy = ls[1], .role = "select.names" });
			for (int i = f->sel_top, k = 0; i < nrows && k < bust_fe_sel_shown(f); i++, k++) {
				int const sl = rows[i];
				char const *const nm = bust_fe_slot_open(f, sl) ? dancer_text(bust_fe_slot_dancer(sl)) : "?????";
				int const nw = bust_tpl_text_width(nm, 1);
				BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = ls[2], .align_x = BUST_UI_MIDDLE, .role = "select.row" }) {
					BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_FIXED), .min_h = ls[3], .pad = { 3, 3, 1, 0 }, .dy = -1, .role = "select.strip" }) {
						bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)nw, .min_h = 1, .role = "select.name" });
						bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)(nw + 16), .min_h = ls[2], .floating = BUST_UI_ON_PARENT,
							.fx = -5, .fy = -2, .role = "select.target" });
					}
				}
			}
			bust_ui_close(&t);
			bust_ui_close(&t);
		}
	}
	bust_ui_tree_run(&t, 0, 0, w, BUST_GFX_HEIGHT);
	int const lx = box[left].x, ly = box[left].y, rx = box[right].x, ry = box[right].y, cx = box[centre].x, cy = box[centre].y;
	/* player 1's card, its name and costume under it */
	if (has) {
		bust_tpl_card(r, box[lcard].x, box[lcard].y, lf[2], lf[3], bust_roster_codes[id], BUST_TPL_GOLD, !bust_fe_slot_open(f, f->slot));
	} else {
		bust_tpl_frame(r, box[lcard].x, box[lcard].y, lf[2], lf[3], BUST_TPL_PLATE, BUST_TPL_GOLD, 2);
	}
	if (si->curtain[0] > 0) {   /* the confirm's curtain closing over the picture, as over the art's portrait */
		int const ch = si->curtain[0] >= BUST_SEL_BODY_H ? lf[3] : si->curtain[0] * lf[3] / BUST_SEL_BODY_H;
		bust_tpl_rect(r, lx + lf[0], ly + lf[1], lf[2], ch, BUST_TPL_PLATE);
		if (ch > 1 && ch < lf[3]) {
			bust_tpl_rect(r, lx + lf[0], ly + lf[1] + ch - 2, lf[2], 2, BUST_TPL_GOLD);
		}
	}
	if (has && si->curtain[0] <= 0) {
		dancer_author(r, id, lx + lf[0] + lf[2] - 3, ly + lf[1] + lf[3] - 3);
	}
	bust_tpl_text(r, lx + tg[0], ly + tg[1], bust_label("select.tag_1p"), 1, BUST_TPL_GOLD);
	if (has) {
		bust_tpl_text_centred(r, lx + lt[0], ly + lt[1], dancer_text(id), 2, bust_fe_slot_open(f, f->slot) ? BUST_TPL_TEXT : BUST_TPL_DIM, tw);
		char cos[24];
		snprintf(cos, sizeof cos, "%s %c", bust_tr_text("tpl.costume"), bust_fe_costume_shown(f) ? 'B' : 'A');
		bust_tpl_text_centred(r, lx + lt[0], ly + lt[2], cos, 1, BUST_TPL_DIM, 0);
	}
	/* the right column: the mode; in Free Play's second pick the opponent's card */
	if (fp_pick && has) {
		int const op = bust_fe_slot_dancer(f->fp_slot);
		bust_tpl_card(r, box[rcard].x, box[rcard].y, rf[2], rf[3], bust_roster_codes[op], BUST_TPL_RED, !bust_fe_slot_open(f, f->fp_slot));
		dancer_author(r, op, rx + rf[0] + rf[2] - 3, ry + rf[1] + rf[3] - 3);
		bust_tpl_text_centred(r, rx + rt[0], ry + rt[3], dancer_text(op), 2, BUST_TPL_TEXT, tw);
	} else {
		bust_tpl_frame(r, box[rcard].x, box[rcard].y, rf[2], rf[3], BUST_TPL_PLATE, BUST_TPL_STROKE, 1);
	}
	if (f->kind == BUST_KIND_PRACTICE) {
		bust_tpl_text_centred(r, rx + rt[0], ry + rt[1], f->tutorial ? bust_tr_text("tpl.tutorial") : bust_label("menu.practice"), 1, BUST_TPL_GOLD, 0);
		bust_tpl_text_centred(r, rx + rt[0], ry + rt[2], bust_tr_text("tpl.l1_r1_mode"), 1, BUST_TPL_DIM, 0);
	}
	if (f->kind == BUST_KIND_LADDER) {
		bust_tpl_text_centred(r, rx + rt[0], ry + rt[1], f->free_play ? bust_tr_text("tpl.free_play") : bust_tr_text("tpl.story_mode"), 1, BUST_TPL_GOLD, 0);
		bust_tpl_text_centred(r, rx + rt[0], ry + rt[2], bust_tr_text("tpl.l1_r1_mode"), 1, BUST_TPL_DIM, 0);
	}
	/* the names: a dark strip each at the game's rows, the cursor's in the game's highlight */
	int const cur = fp_pick ? f->fp_slot : f->slot;
	s16 const *const mk = bust_layv("tpl_select.marks"), *const bk = bust_layv("select.brackets");
	s16 const *const rl = bust_layv("tpl_select.rail");
	u32 const hl = fp_pick ? BUST_TPL_RED : BUST_TPL_GOLD;
	if (has) {
		bust_tpl_rect(r, cx + rl[0], cy + rl[1], rl[2], rl[3] - rl[1], hl);   /* the rail from the card to the list */
	}
	for (int i = f->sel_top, k = 0, row = box[names].child; i < nrows && k < bust_fe_sel_shown(f); i++, k++, row = box[row].next) {
		int const sl = rows[i];
		bool const on = sl == cur, open = bust_fe_slot_open(f, sl);
		char const *const nm = open ? dancer_text(bust_fe_slot_dancer(sl)) : "?????";
		bust_ui_box const *const strip = &box[box[row].child], *const name = &box[strip->child], *const hit = &box[strip->child + 1];
		int const nw = name->w, nx = name->x, y = name->y;
		bust_tpl_rect(r, strip->x, strip->y, strip->w, strip->h, BUST_TPL_PLATE);
		bust_tpl_text(r, nx, y, nm, 1, !open ? BUST_TPL_DIM : on ? hl : BUST_TPL_TEXT);
		if (on) {   /* the brackets beside the name and the two boxes between them (frontend_draw.c's art select, the game's) */
			int const l = nx + bk[1], rr = nx + nw + bk[0], by = y + bk[2], bh = bk[3];
			bust_tpl_rect(r, l, by, 2, bh, hl);
			bust_tpl_rect(r, rr, by, 2, bh, hl);
			for (int in = 2; in <= 3; in++) {
				int const x0 = l + in, x1 = rr - (in - 1), y0 = by + (in - 2), y1 = by + bh - 1 - (in - 2);
				bust_tpl_rect(r, x0, y0, x1 - x0 + 1, 1, hl); bust_tpl_rect(r, x0, y1, x1 - x0 + 1, 1, hl);
				bust_tpl_rect(r, x0, y0, 1, y1 - y0 + 1, hl); bust_tpl_rect(r, x1, y0, 1, y1 - y0 + 1, hl);
			}
			bust_tpl_rect(r, cx + rl[0], y + 3, l - (cx + rl[0]), 2, hl);   /* the rail's stub to the cursor's row */
		}
		bust_hit_add(BUST_HIT_SELECT, sl, hit->x, hit->y, hit->x + hit->w, hit->y + hit->h);
	}
	if (f->sel_top > 0) {
		bust_tpl_text_centred(r, cx + ls[0], cy + mk[0], "^", 1, hl, 0);
	}
	if (f->sel_top + bust_fe_sel_shown(f) < nrows) {
		bust_tpl_text_centred(r, cx + ls[0], cy + ls[1] + bust_fe_sel_shown(f) * ls[2] - 4, "v", 1, hl, 0);
	}
	if (!has) {
		bust_tpl_text_centred(r, cx + ls[0], cy + mk[1], bust_tr_text("tpl.no_dancers"), 2, BUST_TPL_DIM, 0);
	}
}

static void text_versus(bust_frontend const *const f, bust_renderer *const r, int const w)
{
	int const ox = (w - 512) / 2;
	int const cells = bust_fe_vs_cell_count(), pages = (cells + 13) / 14, page0 = f->v_page * 14;
	/* the intro (game/vs_intro.h) moves the template as it moves the art: the header in from the right, the cells flying in */
	bust_vs_intro vdrawn;
	bust_fe_drawn_vs(f, &vdrawn);
	bust_vs_intro const *const vi = &vdrawn;
	bust_tpl_header_at(r, w, vi->header_x * w / 512, bust_label("header.versus"));
	s16 const *const cl = bust_layv("versus.cell"), *const ch = bust_layv("versus.cell_hit"), *const ct = bust_layv("tpl_versus.cell_tags");
	s16 const *const cx = bust_layv("tpl_versus.cell_x"), *const pl = bust_layv("tpl_versus.players"), *const sg = bust_layv("tpl_versus.stage");
	int const both = bust_lay_i("tpl_versus.cell_both", 0);
	/* the screen's boxes: the 512 composition centred in the frame (C's halving); the grid's two rows of seven at the original's
	 * places in it, a cell a pitch apart, each one's flight in its move and its target in it; the players' frames and the
	 * stage's (also its target) at their places */
	enum { TPL_VS_BOXES = 8 + 2 * 14 };
	bust_ui_box box[TPL_VS_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, TPL_VS_BOXES);
	int cell[14], player[2] = { -1, -1 }, stage = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "versus" }) {
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = BUST_GFX_HEIGHT, .role = "versus.composition" }) {
			for (int line = 0; line < 2; line++) {
				BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .gap = (s16)(cx[1] - cl[0]), .floating = BUST_UI_ON_PARENT, .fx = cx[0], .fy = (s16)bust_lay_i("tpl_versus.cell_y", line),
					.role = "versus.cells" }) {
					for (int c = 7 * line; c < 7 * line + 7 && page0 + c < cells; c++) {
						BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = cl[0], .min_h = cl[1],
							.dx = (s16)(vs_cell_wide_x(vi, ox, c) - bust_vs_cell_home_x(c % 7)), .role = "versus.cell" }) {   /* flying in */
							cell[c] = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)(ch[2] - ch[0]),
								.min_h = (s16)(ch[3] - ch[1]), .floating = BUST_UI_ON_PARENT, .fx = ch[0], .fy = ch[1], .role = "versus.target" }) - 1;
						}
					}
				}
			}
			for (int p = 0; p < 2; p++) {
				player[p] = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = pl[3], .min_h = pl[4], .floating = BUST_UI_ON_PARENT,
					.fx = pl[p], .fy = pl[2], .role = "versus.player" });
			}
			stage = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = sg[2], .min_h = sg[3], .floating = BUST_UI_ON_PARENT,
				.fx = sg[0], .fy = sg[1], .role = "versus.stage" });
		}
	}
	bust_ui_tree_run(&t, 0, 0, w, BUST_GFX_HEIGHT);
	for (int c = 0; c < 14 && page0 + c < cells; c++) {
		int const gc = page0 + c, x = box[cell[c]].x, y = box[cell[c]].y;
		bust_ui_box const *const hit = &box[cell[c] + 1];
		bool const open = bust_fe_vs_cell_open(f, gc);
		u32 stroke = BUST_TPL_STROKE;
		int thick = 1;
		for (int p = 1; p >= 0; p--) {
			if (f->v_cursor[p] == gc && !f->v_leave[p]) {
				stroke = p ? BUST_TPL_RED : BUST_TPL_GOLD; thick = 2;
			}
		}
		if (f->v_cursor[0] == gc && f->v_cursor[1] == gc && !f->v_leave[0] && !f->v_leave[1]) {   /* both: a frame in each colour */
			bust_tpl_frame(r, x - both, y - both, cl[0] + 2 * both, cl[1] + 2 * both, BUST_TPL_PLATE, BUST_TPL_RED, 2);
			stroke = BUST_TPL_GOLD;
		}
		bust_tpl_frame(r, x, y, cl[0], cl[1], open ? BUST_TPL_PLATE : BUST_TPL_BACK, stroke, thick);
		bust_tpl_text_centred(r, x + cl[0] / 2, y + bust_lay_i("versus.cell_text", 1), open ? bust_roster_codes[bust_fe_vs_cell_dancer(gc)] : "?", 1, open ? BUST_TPL_TEXT : BUST_TPL_DIM, 0);
		for (int p = 0; p < 2; p++) {
			if (f->v_cursor[p] != gc || f->v_leave[p]) {
				continue;
			}
			bust_tpl_text(r, x + ct[p], y + ct[2], bust_label(p ? "versus.tag_p2" : "versus.tag_p1"), 1, p ? BUST_TPL_RED : BUST_TPL_GOLD);
			if (f->v_phase[p] != 0) {
				bust_tpl_text(r, x + ct[p], y + ct[3], "OK", 1, p ? BUST_TPL_RED : BUST_TPL_GOLD);
			}
		}
		bust_hit_add(BUST_HIT_VERSUS, gc, hit->x, hit->y, hit->x + hit->w, hit->y + hit->h);
	}
	if (pages > 1) {
		char pg[48];
		snprintf(pg, sizeof pg, "< %d / %d >", f->v_page + 1, pages);
		bust_tpl_text_centred(r, ox + bust_lay_i("tpl_versus.pager", 0), bust_lay_i("tpl_versus.pager", 1), pg, 1, BUST_TPL_DIM, 0);
	}
	/* the two players' dancers, and the stage between them */
	s16 const *const ptx = bust_layv("tpl_versus.player_text");
	for (int p = 0; p < 2; p++) {
		int const x = box[player[p]].x;
		bust_tpl_frame(r, x, box[player[p]].y, pl[3], pl[4], BUST_TPL_PLATE, p ? BUST_TPL_RED : BUST_TPL_GOLD, f->v_phase[p] ? 2 : 1);
		if (f->v_leave[p]) {
			bust_tpl_text_centred(r, x + ptx[0], ptx[1], bust_tr_text("tpl.leave"), 2, BUST_TPL_DIM, 0);
		} else if (cells) {
			bust_tpl_text_centred(r, x + ptx[0], ptx[1], dancer_text(bust_fe_vs_cell_dancer(f->v_cursor[p])), 2, BUST_TPL_TEXT, pl[3] - 12);
		}
	}
	{
		bool const picking = f->v_picker >= 0;
		bust_stage_def const *const sd = bust_content_stage(bust_fe_vs_stage_id(f->v_stage));
		char const *const name = !sd ? bust_tr_text("tpl.no_stage") : sd->name[0] ? sd->name : sd->song[0] ? sd->song : sd->code;
		s16 const *const stt = bust_layv("tpl_versus.stage_text");
		bust_ui_box const *const sb = &box[stage];
		int const scx = sb->x + sb->w / 2;
		bust_tpl_frame(r, sb->x, sb->y, sb->w, sb->h, BUST_TPL_PLATE, picking ? (f->v_picker ? BUST_TPL_RED : BUST_TPL_GOLD) : BUST_TPL_STROKE, picking ? 2 : 1);
		if (stage_by_pointer(f)) {
			bust_hit_add(BUST_HIT_SWIPE, 0, sb->x, sb->y, sb->x + sb->w, sb->y + sb->h);
		}
		bust_tpl_text_centred(r, scx, stt[0], bust_tr_text("tpl.stage"), 1, BUST_TPL_DIM, 0);
		bust_tpl_text_centred(r, scx, stt[1], name, 2, BUST_TPL_TEXT, bust_lay_i("tpl_versus.stage_name_w", 0));
		if (picking && f->v_phase[f->v_picker] == 1) {
			bust_tpl_text_centred(r, scx, stt[2], bust_tr_text("tpl.left_right"), 1, BUST_TPL_GOLD, 0);
		}
	}
}

void bust_fe_draw(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r)
{
	int const w = bust_gfx_width(r), h = bust_gfx_height(r);
	if (!bust_fe_screen_art(f, art) && f->screen >= BUST_FE_TITLE && f->screen <= BUST_FE_VERSUS) {
		/* a template screen (no disc art): the static under it, and the title's name in the Display face, in the polygon
		 * pass (the template's plates and words are drawn after it, bust_fe_draw_text) */
		bust_tpl_backdrop(r, w, h);
		if (f->screen == BUST_FE_TITLE) {
			s16 const *const nm = bust_layv("tpl_title.name");
			bust_font_text_draw_centred(r, BUST_TF_DISPLAY, bust_text("tpl.engine_name"), (w - 512) / 2 + nm[0], nm[1], nm[2], BUST_TPL_GOLD, 0x000000u);
		}
	}
	if (f->screen == BUST_FE_TITLE) {
		draw_title(f, art, r, w);
	} else {
		/* the select covers its whole frame (black between its columns: the clear colour is not read) */
		if (!bust_fe_screen_art(f, art) || (f->screen != BUST_FE_SELECT && f->screen != BUST_FE_VERSUS && f->screen != BUST_FE_MENU)) {
			draw_panel(art, r, w, h);
		}
		if (f->screen == BUST_FE_MENU && art->sheet) {
			draw_menu_art(f, art, r, w);
			/* a list opened in place is a submenu: the bottom bar (not over the original's leave or a screen over it) */
			if (f->menu_depth > 0 && f->menu_intro.draw_sub >= 2 && f->menu_intro.draw_sub < BUST_MENU_LEAVE_TUBE_V) {
				bust_fe_draw_bar(art, r, NULL);
			}
		}
		if (f->screen == BUST_FE_SELECT && art->sel_sheet && f->kind != 0) {
			draw_select_art(f, art, r, w);
		}
		if (f->screen == BUST_FE_VERSUS && art->vs_sheet && art->vs_panel) {
			draw_versus_art(f, art, r, w);
		}
	}
}

void bust_fe_draw_text(bust_frontend const *const f, bust_renderer *const r, bool const art_sheet_on)
{
	int const w = bust_gfx_width(r), h = bust_gfx_height(r);
	switch (f->screen) {
	case BUST_FE_TITLE:
		if (!art_sheet_on) {
			text_title(f, r, w);
		}
		break;
	case BUST_FE_MENU:
		if (!art_sheet_on) {
			text_menu(f, r, w, h);   /* with the art, the frame is drawn with the rows */
		}
		break;
	case BUST_FE_SELECT:
		if (!art_sheet_on) {   /* with the art, the mode and the costume are the header's icons */
			text_select(f, r, w);
		} else {
			for (int k = 0; k < 2; k++) {
				if (g_author_mark[k].on) {
					dancer_author(r, g_author_mark[k].id, g_author_mark[k].x, g_author_mark[k].y);
				}
			}
		}
		g_author_mark[0].on = g_author_mark[1].on = false;
		break;
	case BUST_FE_VERSUS:
		if (!art_sheet_on) {
			text_versus(f, r, w);
		}
		break;
	}
}

static void pause_tile(bust_renderer *const r, int x, int y, int const w, int const h, u8 const cr, u8 const cg, u8 const cb, bust_blend const blend)
{
	bust_gfx_tile(r, x, y, w, h, (u32)cr << 16 | (u32)cg << 8 | cb, 0, blend);
}

/* pause_menu (0x80025af4): a window that subtracts 0xc4 from the scene (semi-transparent mode 2), a blue bar on the choice
 * half over the scene (mode 0, ABR 0: tile_draw 0x800377f8 makes any mode but 0xff semi-transparent), and RETRY / QUIT
 * in font 2, palette 0 (the text system, over everything). */
void bust_pause_draw(bust_pause const *p, bust_renderer *const r, bust_ascifont const *const font)
{
	if (!p->active) {
		return;
	}
	int const ox = bust_gfx_origin_x(r), oy = bust_gfx_origin_y(r);
	s16 const *const wn = bust_layv("pause.window"), *const pr = bust_layv("pause.rows"), *const cu = bust_layv("pause.cursor"), *const ht = bust_layv("pause.hit");
	/* the variants' words, their window and cursor (x, width; y and height below) and where the rows' words start (-1:
	 * centred in the composition, each half rounded down) */
	char const *row[3] = { p->retry, p->quit, NULL };
	char const *title = NULL;
	int info = 0;   /* the ask prompt's lines above its title */
	bool const centred = p->prompt || p->ask;   /* the window and the cursor centred in the composition (MIDDLE) */
	int n = 2, wx = 0, ww, wh = wn[2], cx = 0, cw, tx[3] = { -1, -1, -1 }, hx = -1, hw = 0;   /* hx: the rows' targets' x (-1: the cursor's) */
	if (centred) {
		/* the port's: the rows centred, 0x14 apart, under the title's row when there is one; the window as wide as the
		 * widest words need */
		row[0] = bust_tr(p->retry);
		row[1] = bust_tr(p->ask || p->two ? p->quit : p->exit);
		row[2] = p->ask || p->two ? NULL : bust_tr(p->quit);
		n = p->ask || p->two ? 2 : 3;
		title = p->ask ? bust_tr(p->title) : NULL;
		info = p->ask ? (p->info_count < 5 ? p->info_count : 5) : 0;
		int wd = p->width;
		for (int k = 0; k < info; k++) {
			wd = bust_ascifont_width(bust_tr(p->info[k]), 1) + 8 > wd ? bust_ascifont_width(bust_tr(p->info[k]), 1) + 8 : wd;
		}
		for (int k = 0; k < n; k++) {
			wd = bust_ascifont_width(row[k], 2) + 8 > wd ? bust_ascifont_width(row[k], 2) + 8 : wd;
		}
		if (title && bust_ascifont_width(title, 2) + 8 > wd) {
			wd = bust_ascifont_width(title, 2) + 8;
		}
		ww = wd + 2 * wn[1];
		wh = bust_lay_i("pause.prompt", 0) + pr[0] * (n + (title ? 1 : 0) + info);
		cw = wd + 2 * cu[2];
	} else if (bust_art_ja() && !p->view) {
		/* the Japanese pause (its packets: .claude/docs/decomp/japan.md "The pause"): the tile at x 181, 150 wide; the cursor 140 wide at
		 * x 186, blue at half (ABR 0); RETRY and QUIT both at x 211 */
		s16 const *const ja = bust_layv("pause.ja");
		wx = ja[0]; ww = ja[1]; cx = ja[2]; cw = ja[3];
		tx[0] = tx[1] = ja[4];
	} else {
		/* no pad (pause_menu's second branch): the window taller for the pad's picture under the rows (drawn by the caller:
		 * bust_hud_art_draw_no_pad), and in English and Italian the cursor and the window at fixed places */
		s16 const *const np = bust_layv("pause.no_pad");
		bool const fixed = p->no_pad && (bust_lang() == 0 || bust_lang() == 3);
		wx = fixed ? np[3] : p->x1 - wn[1]; ww = fixed ? np[4] : p->width + 2 * wn[1];
		cx = fixed ? np[1] : p->x1 - cu[2]; cw = fixed ? np[2] : p->width + 2 * cu[2];
		wh = p->no_pad ? np[0] : wn[2];
		tx[0] = p->x1; tx[1] = p->x2;
		hx = p->x1 - cu[2]; hw = p->width + 2 * cu[2];   /* the targets from the rows' words, also where the cursor is fixed */
	}
	/* the composition at the frame's origin; the window and the cursor floating in it (centred: MIDDLE), the rows a column
	 * a row's pitch apart from pr[1] (the title the first), each row's words centred or at their x */
	int const head = info + (title ? 1 : 0), top = head * pr[0], lines = n + head;
	enum { PAUSE_BOXES = 4 + 2 * 8 };
	bust_ui_box box[PAUSE_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, PAUSE_BOXES);
	int win = -1, cur = -1, line[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
	BUST_UI_BOX(&t, { .role = "pause" }) {
		win = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)ww, .min_h = (s16)wh, .floating = BUST_UI_ON_PARENT,
			.anchor = (u8)BUST_UI_ANCHOR(centred, 0), .fx = (s16)wx, .fy = wn[0], .role = "pause.window" });
		cur = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)cw, .min_h = cu[1], .floating = BUST_UI_ON_PARENT,
			.anchor = (u8)BUST_UI_ANCHOR(centred, 0), .fx = (s16)cx, .fy = (s16)(top + p->choice * pr[0] + cu[0]), .role = "pause.cursor" });
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_CONTENT), .dir = BUST_UI_COLUMN, .floating = BUST_UI_ON_PARENT, .fy = pr[1], .role = "pause.rows" }) {
			for (int k = 0; k < lines; k++) {
				char const *const s = k < info ? bust_tr(p->info[k]) : k < head ? title : row[k - head];
				int const x = k < head ? -1 : tx[k - head], fnt = k < info ? 1 : 2;
				BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = pr[0], .align_x = x < 0 ? BUST_UI_MIDDLE : BUST_UI_START, .pad = { (s16)(x < 0 ? 0 : x), 0, 0, 0 },
					.role = "pause.row" }) {
					line[k] = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bust_ascifont_width(s, fnt), .min_h = (s16)bust_ascifont_cell(fnt),
						.role = "pause.words" });
				}
			}
		}
	}
	bust_ui_tree_run(&t, ox, oy, 512, BUST_GFX_HEIGHT);
	pause_tile(r, box[win].x, box[win].y, ww, wh, 0xc4, 0xc4, 0xc4, BUST_BLEND_SUBTRACTIVE);
	if (!bust_hit_cursor_hidden()) {
		pause_tile(r, box[cur].x, box[cur].y, cw, cu[1], 0, 0, 0xff, BUST_BLEND_AVG);
	}
	for (int k = 0; k < lines; k++) {
		char const *const s = k < info ? bust_tr(p->info[k]) : k < head ? title : row[k - head];
		bust_ascifont_draw(font, r, 0, 0, box[line[k]].x, box[line[k]].y, s, k < info ? 1 : 2, k < info ? 1 : 0);
	}
	/* a row's target: the cursor's width (the standard pause's: from its rows' words), at the row's lines */
	int const h0 = hx < 0 ? box[cur].x : ox + hx, h1 = h0 + (hx < 0 ? cw : hw);
	for (int k = 0; k < n; k++) {
		int const y = oy + top + k * pr[0];
		bust_hit_add(BUST_HIT_PAUSE, k, h0, y + ht[0], h1, y + ht[1]);
	}
}

void bust_fe_draw_wait(bust_fe_art const *const art, bust_renderer *const r, bust_ascifont const *const font, u32 const ticks, char const *const text)
{
	int w = bust_gfx_width(r), h = bust_gfx_height(r), ox = bust_gfx_origin_x(r), oy = bust_gfx_origin_y(r);
	fill(r, 0, bust_gfx_view_top(r), w, h, 0);
	if (art->menu_noise) {
		draw_noise_wide(art->menu_noise, r, w, ox, 0, h < 256 ? h : 256, (int)((ticks * 37u) & 0x7e), (int)((ticks * 91u) & 127),
			(ticks & 2) != 0, 0x80);
	}
	if (!font || !bust_ascifont_ready(font) || !text) {
		return;
	}
	s16 const *const wn = bust_layv("pause.window"), *const pr = bust_layv("pause.rows");
	int wd = bust_ascifont_width(text, 2) + 8, x0 = 256 - wd / 2;
	pause_tile(r, ox + x0 - wn[1], oy + wn[0], wd + 2 * wn[1], bust_lay_i("pause.prompt", 0) + pr[0], 0xc4, 0xc4, 0xc4, BUST_BLEND_SUBTRACTIVE);   /* one row of the ask box */
	bust_ascifont_draw(font, r, ox, oy, 256 - bust_ascifont_width(text, 2) / 2, pr[1], text, 2, 0);
}

/* Full width, at its own height, centred in the 256 lines (a 240-line movie frame has 8 black rows above and below:
 * inferred, the movie player's display setup is unread). */
void bust_fe_draw_picture(bust_renderer *r, u32 const tex, int const tw, int const th)
{
	int h = th < BUST_GFX_HEIGHT ? th : BUST_GFX_HEIGHT;
	s16 const *const fr = bust_layv("picture.frame");
	sprite(r, tex, bust_gfx_origin_x(r) + fr[0], bust_gfx_origin_y(r) + (BUST_GFX_HEIGHT - h) / 2, fr[1], h, tw, h, 128);
}

/* ---- The list screens in the menus' look (the PC settings, the saves; .claude/docs/engine/MENUS.md "Titles and the list's look", .claude/docs/engine/SETTINGS.md) ---- */

static bool g_bar_drawn;
static int g_help_reserve;
void bust_fe_set_help_reserve(int const px) { g_help_reserve = px > 0 ? px : 0; }
static int g_help_slide;
void bust_fe_set_help_slide(int const px) { g_help_slide = px > 0 ? px : 0; }
int bust_fe_help_reserve(void) { return g_help_reserve; }
bool bust_fe_bar_drawn(void) { return g_bar_drawn; }

/* ── The actions' icons (the port's): the icon set in force (app/pad_icons.h); main.c says the keys bound and the
 * positions (bust_fe_set_icon). ── */
static struct { char key[16]; int btn; } g_icon[BUST_FE_ICON_COUNT];

void bust_fe_set_icon(int const icon, char const *const key_name, int const btn)
{
	if (icon < 0 || icon >= BUST_FE_ICON_COUNT) {
		return;
	}
	char const *k = key_name ? key_name : "";
	if (!strcmp(k, "BACKSPACE")) {
		k = "BKSP";
	} else if (!strcmp(k, "ESCAPE")) {
		k = "ESC";
	}
	snprintf(g_icon[icon].key, sizeof g_icon[icon].key, "%s", k);
	g_icon[icon].btn = btn;
}

/* ORIGINAL's shapes, 7 x 7, rows top to bottom, bit 6 the left column: the cross, the circle, the square, the triangle
 * (the bottom, right, left and top positions) */
static u8 const pad_glyph[4][7] = {
	{ 0x41, 0x22, 0x14, 0x08, 0x14, 0x22, 0x41 },
	{ 0x1c, 0x22, 0x41, 0x41, 0x41, 0x22, 0x1c },
	{ 0x7f, 0x41, 0x41, 0x41, 0x41, 0x41, 0x7f },
	{ 0x08, 0x14, 0x14, 0x22, 0x22, 0x41, 0x7f },
};
static u32 const pad_glyph_rgb[4] = { 0x7fb0ffu, 0xff6060u, 0xff90d0u, 0x40e0a0u };
static int const glyph_of_btn[4] = { 0, 1, 2, 3 };   /* BUST_BTN_BOTTOM .. TOP */

/* A keycap: a grey 1-px outline round a dark plate, the text in the port's small font; returns its width. */
static int keycap(bust_renderer *r, int x, int y, char const *const text, bool const draw)
{
	int const tw = bust_ui_text_width(text), w = tw + 7;
	if (!draw) {
		return w;
	}
	fill(r, x, y, w, BUST_FE_ICON_H, 0xa0a0a0u);
	fill(r, x + 1, y + 1, w - 2, BUST_FE_ICON_H - 2, 0x202020u);
	u32 const k = 0xffu * (u32)fe_shade / 0x80;   /* fading with its screen (the versus select's leave) */
	bust_ui_text(r, x + 4, y + 2, text, k << 16 | k << 8 | k);
	return w;
}

int bust_fe_keycap_width(char const *text) { return keycap(NULL, 0, 0, text, false); }
int bust_fe_keycap_at(bust_renderer *r, int x, int y, char const *text, u16 const depth)
{
	u16 const d = fe_depth;
	fe_depth = depth;
	int const w = keycap(r, x, y, text, true);
	fe_depth = d;
	return w;
}

/* ORIGINAL's pad icon: the shape on a dark disc (Start / Select as caps). A console line shows 1.5 units wide (256 lines
 * over 3/4 of the picture's width): the disc is 16 x 11 units and the 7 x 7 symbol's columns 1.5 units each (alternately
 * 1 and 2), so both look round and square (a square-unit disc would look stretched upward). */
static int original_icon(bust_renderer *r, int x, int y, int const btn, bool const draw)
{
	if (btn == BUST_BTN_START || btn == BUST_BTN_SELECT) {
		return keycap(r, x, y, btn == BUST_BTN_START ? "START" : "SELECT", draw);
	}
	if (btn < 0 || btn > 3) {
		return 0;
	}
	int const g = glyph_of_btn[btn];
	enum { DW = 16 };
	if (draw) {
		fill(r, x + 3, y, DW - 6, BUST_FE_ICON_H, 0x202020u);   /* a disc, near enough at this size */
		fill(r, x, y + 2, DW, BUST_FE_ICON_H - 4, 0x202020u);
		fill(r, x + 1, y + 1, DW - 2, BUST_FE_ICON_H - 2, 0x202020u);
		for (int row = 0; row < 7; row++) {
			for (int col = 0; col < 7; col++) {
				if (pad_glyph[g][row] & (0x40 >> col)) {
					int const c0 = col * 3 / 2, c1 = (col + 1) * 3 / 2;
					fill(r, x + 3 + c0, y + 2 + row, c1 - c0, 1, pad_glyph_rgb[g]);
				}
			}
		}
	}
	return DW;
}

static bool g_icon_pictures;
void bust_fe_set_icon_pictures(bool const on) { g_icon_pictures = on; }

int bust_fe_button_icon(bust_renderer *const r, int const x, int const y, int const btn, bool const draw)
{
	bust_icons_scheme const *const sc = bust_padicons_scheme();
	if (sc->kind == BUST_ICONS_ORIGINAL) {
		return original_icon(r, x, y, btn, draw);
	}
	/* with the pixels for it (bust_fe_set_icon_pictures: the flat layer on a large output) the button's whole picture */
	if (!sc->text && g_icon_pictures && btn >= 0) {
		int const w = bust_padicons_draw(r, sc->layout, btn, false, x, y, BUST_FE_ICON_H, fe_depth, fe_shade, draw && r);
		if (w > 0) {
			return w;
		}
	}
	/* the menus draw at the base resolution, BUST_FE_ICON_H (11) lines: a whole button's picture (a disc with its symbol cut
	 * out, a pill with its name) is a blur there under the one-bit alpha (Circle reads as a cross,
	 * SHARE as a block, the other brands are unreadable). A face button is its bare symbol, as the battle's prompts; any other
	 * button its short name on a cap. */
	if (!sc->text && btn >= 0 && btn < 4) {
		int const w = bust_padicons_draw(r, sc->layout, btn, true, x, y, BUST_FE_ICON_H, fe_depth, fe_shade, draw && r);
		if (w > 0) {
			return w;
		}
	}
	char const *const t = bust_padicons_short(sc->layout, btn);
	return t[0] ? keycap(r, x, y, t, draw) : 0;
}

static int icon_draw(bust_renderer *const r, int const x, int const y, int const icon, bool const draw)
{
	if (icon < 0 || icon >= BUST_FE_ICON_COUNT) {
		return 0;
	}
	if (bust_padicons_scheme()->touch) {
		return 0;   /* the bar's and the help's: none while the touch screen is in hand */
	}
	if (bust_padicons_scheme()->kind == BUST_ICONS_KEYBOARD) {
		return g_icon[icon].key[0] ? keycap(r, x, y, g_icon[icon].key, draw) : 0;
	}
	return bust_fe_button_icon(r, x, y, g_icon[icon].btn, draw);
}
int bust_fe_icon_width(int const icon) { return icon_draw(NULL, 0, 0, icon, false); }

/* A button's name for its cap: the layout's short one, else the console's. */
static char const *button_name(int const btn)
{
	static char const *const plain[BUST_BTN_COUNT] = { "CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "START", "SELECT", "L1", "R1", "L2", "R2", "UP", "DOWN", "LEFT", "RIGHT" };
	bust_icons_scheme const *const sc = bust_padicons_scheme();
	char const *const t = sc->kind == BUST_ICONS_PAD ? bust_padicons_short(sc->layout, btn) : "";
	return t[0] ? t : btn >= 0 && btn < BUST_BTN_COUNT ? plain[btn] : "?";
}

/* Once for each button and icon set kind: the set has no picture for a button a text names. An info line, not a warning:
 * the cap is the designed stand-in (the console's set has no L1 / R1, a touch screen's bar no action icons), and the
 * debug tools' error line shows warnings. */
static void warn_no_picture(int const btn)
{
	static u32 warned[3];
	int const kind = (int)bust_padicons_scheme()->kind;
	if (btn < 0 || btn >= BUST_BTN_COUNT || kind < 0 || kind > 2 || (warned[kind] & (1u << btn))) {
		return;
	}
	warned[kind] |= 1u << btn;
	bust_infof("icons: no picture for the %s button in this icon set (%s); its name is drawn on a cap\n", button_name(btn),
		kind == BUST_ICONS_ORIGINAL ? "original" : kind == BUST_ICONS_KEYBOARD ? "keyboard" : bust_padicons_layout_key(bust_padicons_scheme()->layout));
}

static u32 g_button_sheet;
void bust_fe_set_button_sheet(u32 const tex) { g_button_sheet = tex; }

/* The Dance View sheet's window for a button ([dview] win_*: u w h), NULL when it has none or it is not used: the sheet has
 * R1 and R2 but no L1 or L2, so the shoulders are all their names on caps. */
static s16 const *sheet_window(int const btn)
{
	switch (btn) {
	case BUST_BTN_BOTTOM: return bust_layv("dview.win_cross");
	case BUST_BTN_TOP: return bust_layv("dview.win_triangle");
	case BUST_BTN_LEFT: return bust_layv("dview.win_square");
	case BUST_BTN_RIGHT: return bust_layv("dview.win_circle");
	case BUST_BTN_UP: case BUST_BTN_DOWN: case BUST_BTN_DLEFT: case BUST_BTN_DRIGHT: return bust_layv("dview.win_dpad");
	default: return NULL;
	}
}

int bust_fe_named_button(bust_renderer *const r, int const x, int const y, int const btn, bool const draw)
{
	return bust_fe_named_button_shaded(r, x, y, btn, 0x80, draw);
}

int bust_fe_named_button_shaded(bust_renderer *const r, int const x, int const y, int const btn, int const shade, bool const draw)
{
	/* the console's set: the disc's own picture of the button where its Dance View sheet has one */
	s16 const *const sw = g_button_sheet && bust_padicons_scheme()->kind == BUST_ICONS_ORIGINAL ? sheet_window(btn) : NULL;
	if (sw && sw[1] > 0) {
		if (draw) {
			bust_poly p;
			bust_poly_quad(&p, (f32)x, (f32)(y - 1), (f32)(x + sw[1]), (f32)(y - 1 + sw[2]));
			bust_poly_window(&p, g_button_sheet, 0, (f32)sw[0], 0.0f, (f32)(sw[0] + sw[1]), (f32)sw[2]);
			bust_poly_flat(&p, (u8)shade, (u8)shade, (u8)shade, 0);
			bust_gfx_submit(r, &p);
		}
		return sw[1];
	}
	u16 const depth = fe_depth;
	fe_depth = 0;
	int w = bust_fe_button_icon(r, x, y, btn, draw);
	if (w <= 0) {
		if (draw) {
			warn_no_picture(btn);
		}
		w = keycap(r, x, y, button_name(btn), draw);
	}
	fe_depth = depth;
	if (draw && shade < 0x80) {   /* a look without a shade of its own: darkened as much */
		u8 const off = (u8)((0x80 - shade) * 2);
		bust_poly p;
		bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + BUST_FE_ICON_H));
		bust_poly_flat(&p, off, off, off, 0);
		p.blend = BUST_BLEND_SUBTRACTIVE;
		bust_gfx_submit(r, &p);
	}
	return w;
}

int bust_fe_named_action(bust_renderer *const r, int const x, int const y, int const icon, bool const draw)
{
	if (icon < 0 || icon >= BUST_FE_ICON_COUNT) {
		return 0;
	}
	if (bust_padicons_scheme()->kind == BUST_ICONS_KEYBOARD && !bust_padicons_scheme()->touch && g_icon[icon].key[0]) {
		u16 const depth = fe_depth;
		fe_depth = 0;
		int const w = keycap(r, x, y, g_icon[icon].key, draw);
		fe_depth = depth;
		return w;
	}
	return bust_fe_named_button(r, x, y, g_icon[icon].btn, draw);
}
int bust_fe_draw_icon(bust_renderer *const r, int x, int const y, int const icon) { return icon_draw(r, x, y, icon, true); }

/* The section plate as a pill `w` wide, PLATE_H high, at a shade (0x80 as it is). */
static void plate_pill(bust_fe_art const *art, bust_renderer *r, int x, int y, int w, int shade);

/* The bar's middle, between its buttons, this frame (the help's text goes there: bust_fe_draw_help_box). */
static struct { int x0, x1, y0, y1; } g_bar_mid;
/* the bar's buttons this frame and as last drawn (the automation's state().touch): left, right, the middle's HELP */
static bust_fe_bar_button g_bar_btn[4], g_bar_last[4];
static bool g_name_grid_off;   /* the system's keyboard is up: the name entry shows its name alone */
static int g_name_blink = -1;   /* the name entry's place lit (1) or dark (0) by the music's beat; -1 its own rate */
static int g_help_button = -1;   /* -1 none on this screen, 0 the box off, 1 on */

/* A bar button's boxes in t: its plate content wide (the padding, the action's icon, the label in font 1, at least the
 * layout's least width), the icon and the label centred across it (each half rounded down) and on the pill's rows 1..15 (its
 * art's row 0 is clear). Returns the plate's box. */
static int bar_button_box(bust_ui_tree *const t, bust_fe_art const *const art, char const *const label, int const icon, char const *const role,
	bust_ui_box const where)
{
	s16 const *const bt = bust_layv("bar.button");
	char const *const tx = bust_tr(label);
	int const iw = bust_fe_icon_width(icon), tw = art && bust_ascifont_ready(&art->font) ? bust_ascifont_width(tx, 1) : 0;
	bust_ui_box b = where;
	b.size = (u8)BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_FIXED);
	b.min_w = bt[3];
	b.min_h = 16;
	b.pad[0] = b.pad[1] = bt[1];
	b.pad[2] = 1;
	b.gap = 5;
	b.align_x = BUST_UI_MIDDLE;
	b.align_y = BUST_UI_CENTRE_UP;
	b.role = role;
	int const i = bust_ui_open(t, b);
	if (iw) {
		bust_ui_leaf(t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)iw, .min_h = (s16)BUST_FE_ICON_H, .role = role });
	}
	if (tw) {
		bust_ui_leaf(t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)tw, .min_h = (s16)bust_ascifont_cell(1), .role = role });
	}
	bust_ui_close(t);
	return i;
}

/* A bar button laid out by bar_button_box: the pill (at `shade`; `lit` the template's lit plate), the icon and the label; a
 * click or a tap anywhere over it in hy0..hy1 (a finger's target taller than the pill) presses `bits`. `record`: in the UI
 * record. */
/* The plain list's rows' band as last drawn (y0, y1): between the tabs or the title and the bar. */
static int g_list_area[2];
int bust_fe_list_area_side(int const y) { return g_list_area[1] <= g_list_area[0] ? 0 : y < g_list_area[0] ? -1 : y >= g_list_area[1] ? 1 : 0; }
static int g_list_begin, g_list_end;   /* the last list's rows' top and bottom (bust_fe_list_room) */
bool bust_fe_list_room(int *const y0, int *const y1)
{
	if (g_list_area[1] <= g_list_area[0]) {
		return false;
	}
	int const above = g_list_begin - g_list_area[0], below = g_list_area[1] - g_list_end;
	*y0 = above > below ? g_list_area[0] : g_list_end;
	*y1 = above > below ? g_list_begin : g_list_area[1];
	return *y1 > *y0;
}

/* The bar's CONFIRM shown off and taking no press, HELP left out (bust_fe_set_bar_busy): a key's capture waits; BACK cancels it. */
static bool g_bar_busy, g_button_off;
void bust_fe_set_bar_busy(bool const busy) { g_bar_busy = busy; }

static void bar_button(bust_fe_art const *const art, bust_renderer *const r, bust_ui_box const *const box, int const b, char const *const label, int const icon,
	int shade, bool const lit, int const hy0, int const hy1, u32 const bits, bool const record)
{
	shade = g_button_off ? shade / 2 : shade;   /* off: darker, its word in the locked rows' grey, no target */
	if (b < 0) {
		return;
	}
	bust_ui_box const *const p = &box[b];
	char const *const role = p->role;
	if (record && !bust_ui_plate(role, -1, p->x, p->y, p->x + p->w, p->y + 16, true, p->size)) {
		/* recorded, not drawn */
	} else if (art && art->opt_plate) {
		plate_pill(art, r, p->x, p->y, p->w, shade);
	} else {
		bust_tpl_pill(r, p->x, p->y, p->w, 16, lit ? BUST_TPL_PLATE_ON : BUST_TPL_PLATE);   /* no disc art: the plate's shape */
	}
	int c = p->child;
	if (c >= 0 && bust_fe_icon_width(icon)) {
		bust_ui_box const *const o = &box[c];
		if (!record || bust_ui_add(BUST_UI_ICON, role, -1, o->x, o->y, o->x + o->w, o->y + o->h, 0, 0, NULL)) {
			bust_fe_draw_icon(r, o->x, o->y, icon);
		}
		c = o->next;
	}
	if (c >= 0) {
		bust_ui_box const *const o = &box[c];
		char const *const t = bust_tr(label);
		int const pal = g_button_off ? 4 : 0;
		if (!record || bust_ui_add(BUST_UI_TEXT, role, -1, o->x, o->y, o->x + o->w, o->y + o->h, 1, pal, t)) {
			u8 const was = bust_ascifont_shade;
			bust_ascifont_shade = (u8)(was * fe_shade / 0x80);   /* the label fades with its screen, as the plate does */
			bust_ascifont_draw(&art->font, r, 0, 0, o->x, o->y, t, 1, pal);
			bust_ascifont_shade = was;
		}
	}
	if (!g_button_off) {
		bust_hit_add_bar((int)bits, p->x, hy0, p->x + p->w, hy1);
	}
}

/* What the bar's CONFIRM presses this frame (0: Cross), and the screen's unsafe margins left and right (drawing units). */
static u32 g_bar_confirm;
static int g_safe_x[2];
void bust_fe_set_bar_confirm(u32 const bits) { g_bar_confirm = bits; }
void bust_fe_set_safe_x(int const left, int const right)
{
	g_safe_x[0] = left > 0 ? left : 0;
	g_safe_x[1] = right > 0 ? right : 0;
}

static int g_bar_hold;
void bust_fe_set_bar_hold(int const permille) { g_bar_hold = permille; }

/* The outline of a bar's pill, clockwise from its top's middle, as far as it has filled. Its ends are half circles on the
 * screen, where a unit across is 2/3 of a line; the lengths are in lines. */
static void hold_outline(bust_renderer *const r, f32 const x, f32 const y, f32 const w, f32 const rx, int const permille)
{
	f32 const ry = 8.0f, unit = 1.5f, half = (w - 2.0f * rx) / unit / 2.0f, arc = 3.14159265f * ry;
	f32 const whole = 4.0f * half + 2.0f * arc, end = whole * (f32)permille / 1000.0f;
	f32 const mid = x + w / 2.0f, cy = y + ry;
	for (f32 s = 0.0f; s < end; s += 0.5f) {
		f32 t = s, px, py;
		if (t < half) {
			px = mid + t * unit; py = y;
		} else if ((t -= half) < arc) {
			px = x + w - rx + rx * sinf(t / ry); py = cy - ry * cosf(t / ry);
		} else if ((t -= arc) < 2.0f * half) {
			px = x + w - rx - t * unit; py = y + 2.0f * ry;
		} else if ((t -= 2.0f * half) < arc) {
			px = x + rx - rx * sinf(t / ry); py = cy + ry * cosf(t / ry);
		} else {
			px = x + rx + (t - arc) * unit; py = y;
		}
		bust_poly q;
		bust_poly_quad(&q, px - unit, py - 1.0f, px + unit, py + 1.0f);
		bust_poly_flat(&q, 0xff, 0xff, 0x00, 0);
		bust_gfx_submit(r, &q);
	}
}

void bust_fe_draw_bar_ex(bust_fe_art const *const art, bust_renderer *const r, char const *const left, char const *const right, int const right_icon)
{
	if (g_bar_drawn) {
		return;   /* one bar a frame (a screen's, or the touch screen's for a screen without one) */
	}
	s16 const *const bt = bust_layv("bar.button");
	/* the buttons' margin in from the edges, or half that past the screen's unsafe part (a cutout, a rounded corner): the
	 * larger side's on both, so the bar stays symmetric about the screen's middle */
	int const unsafe = g_safe_x[0] > g_safe_x[1] ? g_safe_x[0] : g_safe_x[1];
	int const M = bt[0] > unsafe + bt[0] / 2 ? bt[0] : unsafe + bt[0] / 2;
	int const BH = bt[2], GAP = bust_lay_i("bar.gap", 0), H = BUST_FE_BAR_H;
	u16 const depth = fe_depth, adepth = bust_ascifont_depth;
	fe_depth = bust_ascifont_depth = 0;   /* the 2D layer: over the menus' art and over a battle's 3D (the far depth sorted under it) */
	int w = bust_gfx_width(r), y0 = bust_gfx_view_bottom(r) - H;   /* on the visible bottom */
	fill_blend(r, 0, y0, w, H, 0x000000u, BUST_BLEND_AVG);   /* half the frame under it */
	fill_blend(r, 0, y0, w, 1, 0x0000ffu, BUST_BLEND_AVG);
	/* a row inside the margins, the buttons centred on its height: CONFIRM (the menus' Cross) or the screen's word for it,
	 * the middle filling what is left (the help's room), the right button BACK or the screen's; without one BACK's place is
	 * kept, so the middle stays as wide. HELP floats at the screen's middle (the buttons' widths differ, so the middle box's
	 * own centre is off it), back in the middle box where the centred one would touch a button. */
	char const *const ll = left ? left : bust_text("bar.confirm");
	char const *const rl = right ? right : bust_text("bar.back");
	int const ri = right ? right_icon : BUST_FE_ICON_BACK;
	char const *const hl = bust_text("bar.help");
	enum { BAR_BOXES = 12 };
	bust_ui_box box[BAR_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, BAR_BOXES);
	int lb = -1, mid = -1, help = -1, rb = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .pad = { (s16)M, (s16)M, 0, 0 }, .gap = (s16)GAP, .align_y = BUST_UI_CENTRE, .role = "bar" }) {
		lb = bar_button_box(&t, art, ll, BUST_FE_ICON_CONFIRM, "bar.confirm", (bust_ui_box){ 0 });
		mid = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)BH, .align_x = BUST_UI_MIDDLE, .role = "bar.middle" });
		if (g_help_button == 0 && !g_bar_busy) {   /* a capture: no HELP at all */
			help = bar_button_box(&t, art, hl, BUST_FE_ICON_HELP, "bar.help",
				(bust_ui_box){ .floating = BUST_UI_ON_ROOT, .anchor = BUST_UI_ANCHOR(1, 0), .fy = (s16)((H - 16) / 2) });
		}
		bust_ui_close(&t);
		rb = bar_button_box(&t, art, rl, ri, right_icon == BUST_FE_ICON_STOP && right ? "bar.stop" : "bar.back", (bust_ui_box){ 0 });
	}
	bust_ui_tree_run(&t, 0, y0, w, H);
	if (help >= 0 && (box[help].x < box[mid].x || box[help].x + box[help].w > box[mid].x + box[mid].w)) {
		box[help].floating = BUST_UI_IN_FLOW;   /* too narrow a frame for the middle: in the middle box's own centre */
		bust_ui_tree_run(&t, 0, y0, w, H);
	}
	g_button_off = g_bar_busy;
	bar_button(art, r, box, lb, ll, BUST_FE_ICON_CONFIRM, 0x80, false, y0, y0 + H, g_bar_confirm ? g_bar_confirm : BUST_PAD_CROSS, true);
	g_button_off = false;
	g_bar_confirm = 0;
	memset(g_bar_btn, 0, sizeof g_bar_btn);
	g_bar_btn[0] = (bust_fe_bar_button){ left ? "play" : "confirm", box[lb].x, y0, box[lb].w, H };
	int const rx = box[rb].x;
	if (right) {
		bar_button(art, r, box, rb, right, right_icon, 0x80, false, y0, y0 + H, right_icon == BUST_FE_ICON_STOP ? BUST_PAD_TRIANGLE : BUST_PAD_BACK, true);
		g_bar_btn[1] = (bust_fe_bar_button){ right_icon == BUST_FE_ICON_STOP ? "stop" : "back", rx, y0, box[rb].w, H };
		if (g_bar_hold > 0) {
			hold_outline(r, (f32)rx, (f32)box[rb].y, (f32)box[rb].w, art && art->opt_plate ? 12.0f : 8.0f, g_bar_hold);
		}
	}
	g_bar_right_x = rx;
	g_bar_mid.x0 = box[mid].x;   /* the help's text: the whole middle (its lines' room, MENUS.md "the help") */
	g_bar_mid.x1 = box[mid].x + box[mid].w;
	g_bar_mid.y0 = y0 + 1;
	g_bar_mid.y1 = y0 + H;
	/* the middle: HELP while the screen has a help and it is off (a tap is SELECT, the help's toggle); with the help on its
	 * text is drawn there and a tap on it turns it off */
	if (help >= 0 && g_bar_mid.x1 > g_bar_mid.x0) {
		bar_button(art, r, box, help, hl, BUST_FE_ICON_HELP, 0x80, false, y0, y0 + H, BUST_PAD_SELECT, true);
		g_bar_btn[2] = (bust_fe_bar_button){ "help", box[help].x, y0, box[help].w, H };
	} else if (g_help_button > 0 && g_bar_mid.x1 > g_bar_mid.x0 && !g_bar_busy) {
		bust_hit_add_bar(BUST_PAD_SELECT, g_bar_mid.x0, y0, g_bar_mid.x1, y0 + H);
		g_bar_btn[2] = (bust_fe_bar_button){ "help", g_bar_mid.x0, y0, g_bar_mid.x1 - g_bar_mid.x0, H };
	}
	g_bar_drawn = true;
	fe_depth = depth;
	bust_ascifont_depth = adepth;
}

/* The title band's button (Start) on its right end, 8 in from the frame's edge: a place of its own, away from the bar's
 * CONFIRM, so a second press or tap meant for a row's value never presses it. APPLY while a screen has staged changes,
 * its plate pulsing; BENCHMARK always on the SHADERS page, off (darker, no target) while no effect is chosen. A click or
 * a tap over it in the band's height is Start. */
static void draw_band_button(bust_fe_art const *const art, bust_renderer *const r, u32 const ticks, char const *const label,
	bool const pulse, bool const off)
{
	s16 const *const bt = bust_layv("bar.button");
	int const M = bt[0], w = bust_gfx_width(r), band_h = bust_lay_i("bar.apply_band", 0);
	u16 const depth = fe_depth, adepth = bust_ascifont_depth;
	fe_depth = bust_ascifont_depth = 0;
	int const ph = (int)(ticks & 63u), tri = pulse ? (ph < 32 ? ph : 63 - ph) : 0;   /* 0..31..0 */
	/* a bar button on the band's right, its margin in, its plate's top at the header label's line */
	enum { APPLY_BOXES = 4 };
	bust_ui_box box[APPLY_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, APPLY_BOXES);
	int b = -1;
	BUST_UI_BOX(&t, { .role = "band" }) {
		b = bar_button_box(&t, art, label, BUST_FE_ICON_APPLY, "band.apply",
			(bust_ui_box){ .floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(2, 0), .fx = (s16)-M, .fy = (s16)(HEADER_LABEL_DY + 1) });
	}
	bust_ui_tree_run(&t, 0, 0, w, band_h);
	g_button_off = off;
	bar_button(art, r, box, b, label, BUST_FE_ICON_APPLY, 0x80 + tri * 2, true, 0, band_h, BUST_PAD_START, false);
	g_button_off = false;
	int const bx = box[b].x, bw = box[b].w;
	g_bar_btn[3] = (bust_fe_bar_button){ pulse ? "apply" : "benchmark", bx, 0, bw, band_h };
	fe_depth = depth;
	bust_ascifont_depth = adepth;
}

void bust_fe_draw_bar(bust_fe_art const *const art, bust_renderer *const r, char const *const left)
{
	bust_fe_draw_bar_ex(art, r, left, bust_text("bar.back"), BUST_FE_ICON_BACK);
}

/* ── The name entry's blink ── */
void bust_fe_set_name_blink(int const lit) { g_name_blink = lit; }
void bust_fe_set_name_grid_off(bool const off) { g_name_grid_off = off; }

/* ── The help's button and box (the port's accessibility help) ── */
void bust_fe_set_help_button(int const state) { g_help_button = state; }

/* The band's "?" is asked for while the screen draws and drawn at the frame's end (bust_fe_frame_end), only when no bar was
 * drawn: the bar's middle holds the help's button then. */
static struct { bust_fe_art const *art; int x, y; bool want; } g_help_req;
static void draw_help_button_now(bust_fe_art const *art, bust_renderer *r, int x, int y);

void bust_fe_draw_help_button(bust_fe_art const *const art, bust_renderer const *const r, int x, int y)
{
	(void)r;
	if (g_help_button < 0 || !art || !bust_ascifont_ready(&art->font)) {
		return;
	}
	g_help_req.art = art; g_help_req.x = x; g_help_req.y = y; g_help_req.want = true;
}

void bust_fe_frame_end(bust_renderer *const r)
{
	if (g_help_req.want && !g_bar_drawn) {
		draw_help_button_now(g_help_req.art, r, g_help_req.x, g_help_req.y);
	}
	g_help_req.want = false;
	g_title_left = -1;
	g_bar_confirm = 0;
	if (g_bar_drawn) {
		memcpy(g_bar_last, g_bar_btn, sizeof g_bar_last);
	} else {
		memset(g_bar_last, 0, sizeof g_bar_last);
	}
	g_bar_drawn = false;
}

int bust_fe_bar_buttons(bust_fe_bar_button out[4])
{
	int n = 0;
	for (int i = 0; i < 4; i++) {
		if (g_bar_last[i].name) {
			out[n++] = g_bar_last[i];
		}
	}
	return n;
}

static void draw_help_button_now(bust_fe_art const *const art, bust_renderer *const r, int x, int y)
{
	if (g_help_button < 0 || !art || !bust_ascifont_ready(&art->font)) {
		return;
	}
	int const gw = bust_ascifont_width("?", 2), gh = bust_ascifont_cell(2);
	/* its place from the band's corner (scripts/data/layout [help] button; the Japanese band's: under its right end). On
	 * the left (the port's): the frame's left edge plus a quarter of the room left of the band's title, 4 to 32 units, and
	 * never closer than 6 to the title; the band's slide moves it with the band */
	s16 const *const hb = bust_layv("help.button");
	if (hb[0] < 256) {
		int const fl = -((bust_gfx_width(r) - 512) / 2);   /* the frame's left edge from the band's origin at rest */
		int const bl = 12 - gw / 2 - 3, bw = 28 + bust_fe_icon_width(BUST_FE_ICON_HELP) - bl;   /* the plate's left, the button's width */
		int const tl = g_title_left >= 0 ? g_title_left : 128;
		int room = tl - 6 - fl - bw, pad = room / 4;
		if (pad > 32) {
			pad = 32;
		}
		if (pad < 4) {
			pad = room > 4 ? 4 : room > 0 ? room : 0;
		}
		x += fl + pad - bl;
	} else {
		x += hb[0];
	}
	y += hb[1];
	u16 const depth = fe_depth, adepth = bust_ascifont_depth;
	fe_depth = bust_ascifont_depth = 0;   /* the 2D layer (over a battle the far depth would sort it under the stage) */
	bool const on = g_help_button > 0;
	/* a dark rounded plate padded to the large "?" (font 2, bright when the box is on): 2 lines above and below, 3 units
	 * aside (a line shows 1.5 units wide), then the key or
	 * button that toggles it */
	int const gx = x + 12 - gw / 2, gy = y + 11 - gh / 2;
	int const px = gx - 3, py = gy - 2, pw = gw + 6, ph = gh + 4;
	fill(r, px + 2, py, pw - 4, ph, 0x101030u);
	fill(r, px, py + 1, pw, ph - 2, 0x101030u);
	bust_ascifont_draw(&art->font, r, 0, 0, gx, gy, "?", 2, on ? 0 : 4);
	bust_fe_draw_icon(r, x + 28, y + 11 - BUST_FE_ICON_H / 2, BUST_FE_ICON_HELP);
	fe_depth = depth;
	bust_ascifont_depth = adepth;
}

void bust_fe_draw_dancer_icons(bust_fe_art const *const art, bust_renderer *const r, bust_records const *const rec)
{
	if (!g_bar_drawn || g_bar_mid.x1 <= g_bar_mid.x0) {
		return;
	}
	int const cells = bust_fe_vs_cell_count(), GAP = 2;
	s16 const *const cl = bust_layv("versus.cell");   /* the cell picture's size (52 x 32) */
	int const W = g_bar_mid.x1 - g_bar_mid.x0, H = g_bar_mid.y1 - g_bar_mid.y0;
	int const per = (cells + 1) / 2;
	if (per <= 0) {
		return;
	}
	/* the largest height whose two lines fit the middle's height (a line clear above and below) and whose `per` icons fit
	 * its width */
	int h = (H - GAP - 2) / 2, w = 0;
	for (; h >= 4; h--) {
		w = h * cl[0] / cl[1];
		if (per * (w + GAP) - GAP <= W) {
			break;
		}
	}
	if (h < 4) {
		return;
	}
	u16 const depth = fe_depth, adepth = bust_ascifont_depth;
	fe_depth = bust_ascifont_depth = 0;   /* the 2D layer, as the bar */
	/* the versus grid's own places (versus_cells, row by row): a dancer is in the same spot on every slot, a locked one's
	 * spot empty */
	int const y0 = (g_bar_mid.y0 + g_bar_mid.y1) / 2 - (2 * h + GAP) / 2;
	int const lx = g_bar_mid.x0 + (W - (per * (w + GAP) - GAP)) / 2;
	for (int gc = 0; gc < cells; gc++) {
		int const d = bust_fe_vs_cell_dancer(gc);
		bool const cleared = rec && rec->cleared[d], open = bust_records_dancer_open(rec, d);
		if (!cleared && !open) {
			continue;
		}
		int const x = lx + (gc % per) * (w + GAP), y = y0 + (gc / per) * (h + GAP);
		int const shade = cleared ? 0x80 : 0x40, ca = bust_fe_vs_cell_art(gc);
		u32 const tex = ca >= 0 && ca < 14 && art ? art->vs_cell[vs_cell_entry(ca) - 1] : 0;
		if (tex) {
			bust_poly p;
			bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
			bust_poly_window(&p, tex, 0, 0.0f, 0.0f, (f32)cl[0], (f32)cl[1]);
			bust_poly_flat(&p, (u8)shade, (u8)shade, (u8)shade, fe_depth);
			p.blend = BUST_BLEND_OPAQUE;
			bust_gfx_submit(r, &p);
			continue;
		}
		/* no cell picture: a plate with the code, dimmed the same way */
		fill(r, x, y, w, h, cleared ? 0x283048u : 0x141824u);
		char const *const code = bust_roster_codes[d];
		int const tw = bust_ui_text_width(code);
		if (tw <= w && BUST_UI_FONT_LINE <= h + 2) {
			bust_ui_text(r, x + (w - tw) / 2, y + (h - 7) / 2, code, cleared ? 0xf0f0f0u : 0x787878u);
		}
	}
	fe_depth = depth;
	bust_ascifont_depth = adepth;
}

int bust_fe_help_box_height(void) { return BUST_FE_HELP_LINES * BUST_UI_FONT_LINE + 2 * bust_lay_i("help_box.box", 1); }

bool bust_fe_draw_help_box(bust_renderer *const r, char const *text, bool const bar)
{
	if (bar && g_bar_drawn && g_bar_mid.x1 > g_bar_mid.x0) {
		/* in the bar's middle, between its buttons: up to help_box.bar_lines lines centred on the bar, on its background */
		enum { MAXL = 4 };
		int nl = bust_lay_i("help_box.bar_lines", 0);
		if (nl < 1) {
			nl = 1;
		}
		if (nl > MAXL) {
			nl = MAXL;
		}
		char bl[MAXL][BUST_UI_LINE_MAX];
		bool bover = false;
		int bw = g_bar_mid.x1 - g_bar_mid.x0;
		int bn = bust_ui_text_wrap(text, bw, bl, nl, &bover);
		/* the font's line pitch, closed up to fit the bar when the text takes more lines (the glyphs are 7 high: 8 still
		 * leaves a line between) */
		int const pitch = bn > 0 && (g_bar_mid.y1 - g_bar_mid.y0 - 1) / bn < BUST_UI_FONT_LINE ? (g_bar_mid.y1 - g_bar_mid.y0 - 1) / bn : BUST_UI_FONT_LINE;
		/* the lines a column in the middle's middle (each half rounded down) and a line lower, each centred across */
		bust_ui_box box[1 + MAXL];
		bust_ui_tree t;
		bust_ui_tree_begin(&t, box, 1 + MAXL);
		BUST_UI_BOX(&t, { .dir = BUST_UI_COLUMN, .align_x = BUST_UI_CENTRE, .align_y = BUST_UI_MIDDLE, .dy = 1, .role = "bar.help_text" }) {
			for (int i = 0; i < bn; i++) {
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bust_ui_text_width(bl[i]), .min_h = (s16)pitch });
			}
		}
		bust_ui_tree_run(&t, g_bar_mid.x0, g_bar_mid.y0, bw, g_bar_mid.y1 - g_bar_mid.y0);
		for (int i = 0; i < bn; i++) {
			bust_ui_text(r, box[1 + i].x, box[1 + i].y, bl[i], 0xf0f0f0u);
		}
		return bover;
	}
	s16 const *const bx = bust_layv("help_box.box");
	int const W = bx[0], PAD = bx[1];
	char lines[BUST_FE_HELP_LINES][BUST_UI_LINE_MAX];
	bool over = false;
	int n = bust_ui_text_wrap(text, W - 2 * PAD, lines, BUST_FE_HELP_LINES, &over);
	int const h = bust_fe_help_box_height();
	int const y = bust_gfx_view_bottom(r) - (bar ? BUST_FE_BAR_H : 0) - bx[2] - h + g_help_slide;
	/* the box centred across the frame, bx[2] above the bar (moved down by its slide), its lines from its padding a line apart */
	bust_ui_box box[2 + BUST_FE_HELP_LINES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, 2 + BUST_FE_HELP_LINES);
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "help" }) {
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)W, .min_h = (s16)h, .dir = BUST_UI_COLUMN, .pad = { (s16)PAD, (s16)PAD, (s16)(PAD + 1), 0 },
			.role = "help.box" }) {
			for (int i = 0; i < n; i++) {
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bust_ui_text_width(lines[i]), .min_h = BUST_UI_FONT_LINE });
			}
		}
	}
	bust_ui_tree_run(&t, 0, y, bust_gfx_width(r), h);
	u16 const depth = fe_depth;
	fe_depth = 0;   /* the 2D layer */
	fill_blend(r, box[1].x, box[1].y, W, h, 0x000000u, BUST_BLEND_AVG);
	fe_depth = depth;
	for (int i = 0; i < n; i++) {
		bust_ui_text(r, box[2 + i].x, box[2 + i].y, lines[i], 0xf0f0f0u);
	}
	return over;
}

static void list_layout(bust_look const *look, int w, int h, int n, int cursor, bool want_stacked, bust_fe_list_layout_t *l);

static struct { char const *const *names; int count, current; } g_tabs;
void bust_fe_set_list_tabs(char const *const *const names, int const count, int const current)
{
	g_tabs.names = names;
	g_tabs.count = count > 1 ? count : 0;
	g_tabs.current = current;
}

static struct { int label_w[2], value_w[2], slide_w[2]; } g_widths;
void bust_fe_set_list_widths(int const label_w[2], int const value_w[2], int const slide_w[2])
{
	memset(&g_widths, 0, sizeof g_widths);
	if (label_w) {
		memcpy(g_widths.label_w, label_w, sizeof g_widths.label_w);
	}
	if (value_w) {
		memcpy(g_widths.value_w, value_w, sizeof g_widths.value_w);
	}
	if (slide_w) {
		memcpy(g_widths.slide_w, slide_w, sizeof g_widths.slide_w);
	}
}

void bust_fe_list_layout(int const w, int const h, int n, int const cursor, bool const want_stacked, bust_fe_list_layout_t *l)
{
	list_layout(NULL, w, h, n, cursor, want_stacked, l);
}

static void list_layout(bust_look const *const look, int const w, int const h, int n, int const cursor, bool const want_stacked, bust_fe_list_layout_t *l)
{
	/* the menu's 512-wide frame centred, the rows between x 32 and 480 of it, kept 12 inside the drawing space */
	s16 const *lx = bust_look_v(look, "x"), *const tp = bust_look_v(look, "top"), *const bt = bust_look_v(look, "bottom"), *const pm = bust_look_v(look, "pitch_min"),
		*const pt = bust_look_v(look, "pitch");
	int const ox = (w - 512) / 2;
	l->x0 = ox + lx[0] < lx[2] ? lx[2] : ox + lx[0];
	l->x1 = ox + lx[1] > w - lx[2] ? w - lx[2] : ox + lx[1];
	l->stacked = want_stacked;
	/* the rows 36 apart from y 46 (under the 33-line band; the main menu's start at 64) while they fit, closing up to end above the bottom bar and the help box past that, at most nine shown
	 * and scrolled with the cursor; a short frame starts higher and shows fewer, at least 20 apart */
	l->top = h >= 256 ? tp[0] : h / 4 < tp[1] ? tp[1] : h / 4;
	l->top += g_tabs.count ? bust_layv("list.tabs")[2] : 0;
	/* the last row's frame (to y + 22, + 18 stacked) ends above the bar and the help box */
	int const bottom = h - BUST_FE_BAR_H - bt[0] - bt[1] - (l->stacked ? bt[2] : 0), min_pitch = pm[l->stacked ? 1 : 0];   /* the help is in the bar */
	int const span = bottom - l->top < 0 ? 0 : bottom - l->top;
	int max_shown = span / min_pitch + 1;
	if (max_shown > bust_look_v(look, "rows_max")[0]) {
		max_shown = bust_look_v(look, "rows_max")[0];
	}
	l->shown = n < max_shown ? n : max_shown;
	l->first = 0;
	if (n > l->shown) {
		l->first = cursor - l->shown / 2;
		if (l->first < 0) {
			l->first = 0;
		}
		if (l->first > n - l->shown) {
			l->first = n - l->shown;
		}
	}
	int const base = pt[l->stacked ? 1 : 0];
	l->pitch = l->shown <= 1 || base * (l->shown - 1) <= span ? base : span / (l->shown - 1);
}

/* `s` in capitals (the fonts' lower case is a small-capital face: 2x read as 2u), a character `font` has no glyph for spelt
 * out where it has a word (font 2 has no '&': AND) */
static void font_text(char const *s, int const font, char *const out, size_t const size)
{
	size_t n = 0;
	while (s && *s && n + 1 < size) {
		char const c = *s >= 'a' && *s <= 'z' ? (char)(*s - 'a' + 'A') : *s;
		if (c == '&' && !bust_ascifont_has('&', font)) {
			char const *const and_word = bust_tr_text("list.and");
			size_t const an = strlen(and_word);
			if (n + an + 1 < size) {
				memcpy(out + n, and_word, an); n += an;
			}
			s++;
			continue;
		}
		out[n++] = c;
		s++;
	}
	out[n] = 0;
}

/* the prefix of `s` that fits `room` pixels in `font` (font_text) */
static void fit_text(char const *const s, int const room, int const font, char *out, size_t const size)
{
	font_text(s, font, out, size);
	char full[96];
	snprintf(full, sizeof full, "%s", out);
	for (size_t n = strlen(out); n > 0 && bust_ascifont_width(out, font) > room; n--) {
		out[n - 1] = 0;
	}
	bust_text_log_cut(full, out, room);
}

/* `s` (font_text) broken at spaces into at most `max` lines that each fit `room` pixels in `font` (the last one cut to fit);
 * the number of lines */
/* The lines a row's label wraps to: two, a question's line (BUST_FE_WIDGET_LINE) as many as this, a paragraph at the
 * list's line spacing. */
enum { LIST_LINES_MAX = 6 };

static int wrap_text(char const *s, int room, int font, char out[][48], int max)
{
	char t[96];
	font_text(s, font, t, sizeof t);
	int n = 0;
	char const *p = t;
	while (*p == ' ') {
		p++;
	}
	while (*p && n < max) {
		if (n == max - 1 || bust_ascifont_width(p, font) <= room) {
			fit_text(p, room, font, out[n++], 48); break;
		}
		/* the longest run of whole words that fits; a single word too long is cut */
		char const *best = NULL;
		for (char const *q = p; *q; q++) {
			if (*q != ' ') {
				continue;
			}
			char line[96];
			snprintf(line, sizeof line, "%.*s", (int)(q - p), p);
			if (bust_ascifont_width(line, font) > room) {
				break;
			}
			best = q;
		}
		if (!best) {
			fit_text(p, room, font, out[n++], 48); break;
		}
		snprintf(out[n++], 48, "%.*s", (int)(best - p), p);
		p = best;
		while (*p == ' ') {
			p++;
		}
	}
	return n;
}

enum { LIST_VALUE_FONT = 1 };   /* the values: the text system's narrower face (font 2 runs about 18 pixels a character) */

bool bust_fe_draw_name_entry(bust_fe_art const *const art, bust_renderer *const r, u32 const ticks, char const *const title, char const *const name, int const places,
	int const place, char const *const *grid, int const grid_rows, int const grid_cols, char const *const buttons[3], int const gx, int const gy)
{
	if (!bust_fe_draw_list_flags(art, r, ticks, title, NULL, 0, -1, 0)) {
		return false;
	}
	u16 const depth = fe_depth;
	fe_depth = 0;
	int const w = bust_gfx_width(r);
	s16 const *const ne = bust_layv("name_entry.name"), *const ng = bust_layv("name_entry.grid"), *const nb = bust_layv("name_entry.buttons");
	int const pw = ne[1], cw = ng[1], ch = ng[2], bw = nb[1];
	/* the screen's boxes, each group centred in the frame (MIDDLE: w / 2 - its width / 2): the name's places side by side; the
	 * grid a column of rows a cell high, a cell per character from the row's start (its target); SPACE, BACKSPACE and FINISH
	 * `bgap` apart (their targets) */
	enum { NAME_BOXES = 128 };
	bust_ui_box box[NAME_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, NAME_BOXES);
	int name_row = -1, cells = -1, btn_row = -1;
	BUST_UI_BOX(&t, { .role = "name_entry" }) {
		name_row = bust_ui_open(&t, (bust_ui_box){ .dir = BUST_UI_ROW, .floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(1, 0), .fy = ne[0], .role = "name_entry.name" });
		for (int k = 0; k < places; k++) {
			bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)pw, .min_h = 1, .role = "name_entry.place" });
		}
		bust_ui_close(&t);
		cells = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_CONTENT), .min_w = (s16)(grid_cols * cw), .dir = BUST_UI_COLUMN,
			.floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(1, 0), .fy = ng[0], .role = "name_entry.grid" });
		for (int row = 0; row < grid_rows; row++) {
			BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)ch, .dir = BUST_UI_ROW, .role = "name_entry.row" }) {
				for (int col = 0; col < grid_cols && grid[row][col]; col++) {
					bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)cw, .min_h = (s16)ch, .role = "name_entry.cell" });
				}
			}
		}
		bust_ui_close(&t);
		btn_row = bust_ui_open(&t, (bust_ui_box){ .dir = BUST_UI_ROW, .gap = nb[2], .floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(1, 0), .fy = nb[0],
			.role = "name_entry.buttons" });
		for (int b = 0; b < 3; b++) {
			bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bw, .min_h = (s16)ch, .role = "name_entry.button" });
		}
		bust_ui_close(&t);
	}
	bust_ui_tree_run(&t, 0, 0, w, BUST_GFX_HEIGHT);
	/* the name: a place per letter, each underlined; the place being written blinks: to the menu song's beat
	 * (bust_fe_set_name_blink), else 0.48 s on, 0.48 off */
	int const len = (int)strlen(name);
	for (int k = 0, b = box[name_row].child; k < places && b >= 0; k++, b = box[b].next) {
		int const x = box[b].x, ny = box[b].y;
		bool const here = k == place, lit = !here || (g_name_blink >= 0 ? g_name_blink == 1 : ((ticks / 24) & 1) == 0);
		if (k < len && name[k] != ' ') {
			char const t1[2] = { name[k], 0 };
			bust_ascifont_draw(&art->font, r, 0, 0, x + (pw - bust_ascifont_width(t1, 2)) / 2, ny, t1, 2, 0);   /* the highlight: apart from the grid's letters */
		}
		if (lit) {
			fill(r, x + 2, ny + ne[2], pw - 4, 2, here ? 0xffd040u : 0xc0c0c0u);
		}
	}
	{   /* the name's row: a target of its own after the buttons (a tap brings up the system's keyboard) */
		bust_ui_box const *const nr = &box[name_row];
		bust_hit_add(BUST_HIT_LIST, grid_rows * grid_cols + 3, nr->x, nr->y - 4, nr->x + nr->w, nr->y + ne[2] + 4);
	}
	if (g_name_grid_off) {   /* the system's keyboard types: no grid or buttons under it, nor their targets */
		fe_depth = depth;
		return true;
	}
	/* the grid: a cell per character, the cursor's boxed in gold */
	for (int row = 0, rb = box[cells].child; row < grid_rows && rb >= 0; row++, rb = box[rb].next) {
		for (int col = 0, b = box[rb].child; col < grid_cols && grid[row][col] && b >= 0; col++, b = box[b].next) {
			int const x = box[b].x, y = box[b].y;
			bool const on = row == gy && col == gx;
			char const t1[2] = { grid[row][col], 0 };
			bust_ascifont_draw(&art->font, r, 0, 0, x + (cw - bust_ascifont_width(t1, 2)) / 2, y + 2, t1, 2, on ? 0 : 1);
			if (on) {
				outline(r, x + 1, y, x + cw - 2, y + ch - 2, 0xffd040u);
			}
			bust_hit_add(BUST_HIT_LIST, row * grid_cols + col, x, y, x + box[b].w, y + box[b].h);
		}
	}
	/* SPACE, BACKSPACE, FINISH */
	for (int b = 0, bb = box[btn_row].child; b < 3 && bb >= 0; b++, bb = box[bb].next) {
		int const x = box[bb].x, by = box[bb].y;
		bool const on = gy == grid_rows && gx == b;
		char const *const t1 = bust_tr(buttons[b]);
		bust_ascifont_draw(&art->font, r, 0, 0, x + (bw - bust_ascifont_width(t1, 2)) / 2, by + 2, t1, 2, on ? 0 : 1);
		if (on) {
			outline(r, x, by, x + bw - 1, by + ch - 2, 0xffd040u);
		}
		bust_hit_add(BUST_HIT_LIST, grid_rows * grid_cols + b, x, by, x + box[bb].w, by + box[bb].h);
	}
	fe_depth = depth;
	return true;
}

bool bust_fe_draw_list(bust_fe_art const *const art, bust_renderer *const r, u32 const ticks, char const *const title, bust_fe_list_row const *rows, int n,
	int cursor)
{
	return bust_fe_draw_list_flags(art, r, ticks, title, rows, n, cursor, 0);
}

enum { VALUE_ICON_GAP = 4 };

/* A value's width in font LIST_VALUE_FONT, with its leading button icon (BUST_FE_VALUE_ICON) when it has one. */
static int value_width(char const *const v)
{
	if (v[0] == BUST_FE_VALUE_ICON && v[1]) {
		int const iw = bust_fe_button_icon(NULL, 0, 0, v[1] - 'A', false);
		return (iw ? iw + VALUE_ICON_GAP : 0) + bust_ascifont_width(v + 2, LIST_VALUE_FONT);
	}
	return bust_ascifont_width(v, LIST_VALUE_FONT);
}

/* The lines `label` takes in font 2 wrapped to `room`; 99 when a word is wider than it. */
static int label_lines(char const *const label, int const room)
{
	char t[96];
	font_text(label, 2, t, sizeof t);
	int lines = 1, line = 0, space = bust_ascifont_width(" ", 2);
	for (char *p = t; *p;) {
		char *e = p;
		while (*e && *e != ' ') {
			e++;
		}
		char const c = *e;
		*e = 0;
		int const ww = bust_ascifont_width(p, 2);
		*e = c;
		if (ww > room) {
			return 99;
		}
		if (line && line + space + ww > room) {
			lines++;
			line = 0;
		}
		line += (line ? space : 0) + ww;
		p = *e ? e + 1 : e;
	}
	return lines;
}

/* The sliders of the list as last drawn: each row's track's x and width (0 none). */
static struct { int x, w, y0, y1; } g_sliders[64];

int bust_fe_list_sliders(int (*const out)[5], int const max)
{
	int n = 0;
	for (int i = 0; i < BUST_ARRAY_LEN(g_sliders) && n < max; i++) {
		if (g_sliders[i].w > 0) {
			int const v[5] = { i, g_sliders[i].x, g_sliders[i].y0, g_sliders[i].w, g_sliders[i].y1 - g_sliders[i].y0 };
			memcpy(out[n++], v, sizeof v);
		}
	}
	return n;
}

int bust_fe_list_slider_at(int const row, int const x)
{
	if (row < 0 || row >= BUST_ARRAY_LEN(g_sliders) || g_sliders[row].w <= 0) {
		return -1;
	}
	int const v = (x - g_sliders[row].x) * 1000 / g_sliders[row].w;
	return v < 0 ? 0 : v > 1000 ? 1000 : v;
}

static bust_fe_widget const *widget_of(bust_fe_list_row const *const row, bust_fe_widget_kind const kind)
{
	return row->widget && row->widget->kind == kind ? row->widget : NULL;
}

/* The room left of a row's value, and of its slider and the value's column beside it. */
/* A row whose value (a slider's: the slider and its value) goes under its label, which would not fit beside it in two lines. */
/* The key rows' places (BUST_FE_WIDGET_KEYS): KEY_SEP apart, each g_key_cell wide: the widest key name the list shows, at least
 * "MOUSE L" and at most "BACKSPACE", so the places line up as two columns (set by the list before its layout). */
enum { KEY_SEP = 9 };
static int g_key_cell;
static int key_cell_w(void) { return g_key_cell; }

static void key_cells(bust_fe_list_row const *const rows, int const n)
{
	int w = bust_ascifont_width("MOUSE L", LIST_VALUE_FONT);
	int const most = bust_ascifont_width("BACKSPACE", LIST_VALUE_FONT);
	for (int i = 0; i < n; i++) {
		bust_fe_widget const *const kw = rows[i].widget && rows[i].widget->kind == BUST_FE_WIDGET_KEYS ? rows[i].widget : NULL;
		for (int k = 0; kw && k < kw->choice_count; k++) {
			int const t = bust_ascifont_width(kw->choices[k], LIST_VALUE_FONT);
			w = t > w ? t : w;
		}
	}
	g_key_cell = (w < most ? w : most) + 8;
}

/* A row's value's width: its places for a key row, else its text. */
static int row_value_w(bust_fe_list_row const *const row)
{
	bust_fe_widget const *const kw = row->widget && row->widget->kind == BUST_FE_WIDGET_KEYS ? row->widget : NULL;
	if (row->widget && row->widget->kind == BUST_FE_WIDGET_FIELD) {
		return BUST_FE_FIELD_W;
	}
	return kw ? kw->choice_count * g_key_cell + (kw->choice_count - 1) * KEY_SEP : value_width(row->value);
}

/* Whether a row's value goes under its label: the label would not fit beside it in two lines. */
static bool row_under(bust_fe_list_row const *const row, int const room, int const gap)
{
	if (widget_of(row, BUST_FE_WIDGET_SLIDER)) {
		s16 const *const sl = bust_layv("list.slider");
		return label_lines(row->label, room - sl[0] - sl[1] - 2 * gap) > 2;
	}
	return !row->heading && row->value && label_lines(row->label, room - row_value_w(row) - gap) > 2;
}

static int row_label_room(bust_fe_list_row const *const row, int const room, int gap)
{
	if (row_under(row, room, gap)) {
		return room;
	}
	if (!widget_of(row, BUST_FE_WIDGET_SLIDER)) {
		return row->value ? room - row_value_w(row) - gap : room;
	}
	s16 const *const sl = bust_layv("list.slider");
	return room - sl[0] - sl[1] - 2 * gap;
}

static void slider_target(int const row, int const x, int const w, int const y0, int const y1, int const reach)
{
	if (row < BUST_ARRAY_LEN(g_sliders)) {
		g_sliders[row].x = x;
		g_sliders[row].w = w;
		g_sliders[row].y0 = y0;
		g_sliders[row].y1 = y1;
	}
	bust_hit_add(BUST_HIT_SLIDER, row, x - reach, y0, x + w + reach, y1);
}

/* A slider in the plain list: a dark track, the line up to the value, the thumb over it. */
static void draw_slider(bust_renderer *const r, int const row, int x1, int const y, int const permille, bool const sel)
{
	s16 const *const sl = bust_layv("list.slider");
	int const w = sl[0], x = x1 - sl[1] - w, at = w * permille / 1000;
	fill(r, x, y - 1, w, 4, 0x303030u);
	fill(r, x, y, at, 2, sel ? 0xffff00u : 0xa0a000u);
	fill(r, x + at - sl[2] / 2, y + 1 - sl[3] / 2, sl[2], sl[3], sel ? 0xffffffu : 0xa0a0a0u);
	slider_target(row, x, w, y - sl[4], y + sl[4], sl[4]);
}

/* ── What a list's style draws with (app/list_draw.h), for the row g_lst holds ─────────────────────────────── */

static struct { bust_fe_art const *art; bust_renderer *r; bust_look const *look; bust_lst_row const *row; int mark; bool row_hit; } g_lst;

/* A styled row's units of the pitch: two for choices under a name of their own (the look's `titles`), or for any setting
 * (choices, a value, a slider) when the style's `units` says the page's settings take two lines (`page_units`). */
static int row_units(bust_fe_list_row const *const row, bust_look const *const look, int const page_units)
{
	s16 const *const titles = bust_look_opt(look, "titles", NULL);
	if (row->heading) {
		return 1;
	}
	if (titles && titles[0] && widget_of(row, BUST_FE_WIDGET_CHOICES)) {
		return 2;
	}
	bool const setting = widget_of(row, BUST_FE_WIDGET_CHOICES) || widget_of(row, BUST_FE_WIDGET_SLIDER) || (row->value && !row->widget);
	return page_units == 2 && setting ? 2 : 1;
}

static u32 pair_texture(bust_fe_art const *const art, int const texels, int const palette)
{
	return texels >= 0 && texels < 5 && palette >= 0 && palette < 5 ? art->opt_pair[texels][palette] : 0;
}

/* A piece of the disc's art as its packet has it: p = w h u0 v0 u1 v1, the texels stretched over it (u0 > u1 mirrors). */
static void look_piece(bust_renderer *const r, u32 const tex, int const row, int const x, int const y, s16 const *const p)
{
	f32 x0 = (f32)x, x1 = (f32)(x + p[0]), u0 = p[2], u1 = p[4];
	if (!clip_run(&x0, &x1, &u0, &u1)) {
		return;
	}
	u8 const shade = (u8)(0x80 * fe_shade / 0x80);
	bust_poly q;
	bust_poly_quad(&q, x0, (f32)y, x1, (f32)(y + p[1]));
	bust_poly_window(&q, tex, (u32)row, u0, p[3], u1, p[5]);
	bust_poly_flat(&q, shade, shade, shade, fe_depth);
	q.blend = fe_blend;
	bust_gfx_submit(r, &q);
}

bool bust_lst_has(int const texels, int const palette) { return g_lst.art && pair_texture(g_lst.art, texels, palette) != 0; }

void bust_lst_sprite(int const texels, int const palette, int const pal_row, int const x, int const y, int const u, int const v, int const w, int const h, int const shade)
{
	/* a piece 12 lines high or more is a plate's, a smaller one a picture on it (a badge's word, a thumb) */
	if (bust_lst_has(texels, palette) && bust_ui_add(h >= 12 ? BUST_UI_PLATE : BUST_UI_MARK, NULL, g_lst.row->index, x, y, x + w, y + h, 0, pal_row, NULL)) {
		sprite_uvs(g_lst.r, pair_texture(g_lst.art, texels, palette), pal_row, x, y, u, v, w, h, false, shade);
	}
}

void bust_lst_pieces(char const *const key, int const x, int const y)
{
	s16 const *const t = bust_lst_look(key);
	for (int k = 3; t && bust_lst_has(t[0], t[1]) && k + 8 <= BUST_LOOK_VALUES && t[k + 2] > 0; k += 8) {
		if (!bust_ui_add(BUST_UI_MARK, NULL, g_lst.row->index, x + t[k], y + t[k + 1], x + t[k] + t[k + 2], y + t[k + 1] + t[k + 3], 0, t[2], NULL)) {
			continue;
		}
		look_piece(g_lst.r, pair_texture(g_lst.art, t[0], t[1]), t[2], x + t[k], y + t[k + 1], t + k + 2);
	}
}

void bust_lst_picture(int const texels, int const palette, int const x, int const y)
{
	bust_fe_widget const *const wd = g_lst.row ? g_lst.row->row->widget : NULL;
	for (int k = 0; wd && k < wd->art_count; k++) {
		bust_opt_prim const *const p = &wd->art[k];
		bust_lst_sprite(texels, palette, p->row, x + p->x, y + p->y, p->u0, p->v0, p->w, p->h, 0x80);
	}
}

void bust_lst_fill(int const x, int const y, int const w, int const h, u32 const rgb)
{
	if (bust_ui_add(BUST_UI_MARK, NULL, g_lst.row->index, x, y, x + w, y + h, 0, 0, NULL)) {
		fill(g_lst.r, x, y, w, h, rgb);
	}
}

void bust_lst_pill(int const x, int const y, int const w, int const h, u32 const rgb)
{
	if (bust_ui_add(BUST_UI_PLATE, NULL, g_lst.row->index, x, y, x + w, y + h, 0, 0, NULL)) {
		bust_tpl_pill(g_lst.r, x, y, w, h, rgb ? rgb : BUST_TPL_BAND);
	}
}

void bust_lst_section(int const x, int const y, int const w, int const shade)
{
	if (!bust_ui_add(BUST_UI_PLATE, NULL, g_lst.row->index, x, y, x + w, y + 16, 0, 0, NULL)) {
		return;
	}
	if (g_lst.art->opt_plate) {
		plate_pill(g_lst.art, g_lst.r, x, y, w, shade);
	} else {
		bust_tpl_pill(g_lst.r, x, y, w, 16, BUST_TPL_BAND);   /* no disc art: the plate's shape */
	}
}

void bust_lst_text(char const *const s, int const x, int const y, int const font, int const pal)
{
	if (bust_ui_add(BUST_UI_TEXT, NULL, g_lst.row->index, x, y, x + bust_ascifont_width(s, font), y + bust_ascifont_cell(font), font, pal, s)) {
		bust_ascifont_draw(&g_lst.art->font, g_lst.r, 0, 0, x, y, s, font, pal);
	}
}

int bust_lst_width(char const *const s, int const font) { return bust_ascifont_width(s, font); }
int bust_lst_cell(int const font) { return bust_ascifont_cell(font); }
void bust_lst_fit(char const *const s, int const room, int const font, char *const out, size_t const size) { fit_text(s, room, font, out, size); }
int bust_lst_icon(int const icon, int const x, int const y)
{
	int const w = icon_draw(NULL, x, y, icon, false);
	return w && bust_ui_add(BUST_UI_ICON, NULL, g_lst.row->index, x, y, x + w, y + BUST_FE_ICON_H, 0, 0, NULL) ? icon_draw(g_lst.r, x, y, icon, true) : w;
}
s16 const *bust_lst_look(char const *const key) { return bust_look_opt(g_lst.look, key, NULL); }

void bust_lst_tap_choice(int const k, int const x0, int const y0, int const x1, int const y1)
{
	bust_hit_add(BUST_HIT_OPTION, g_lst.row->index | (k + 1) << 8, x0, y0, x1, y1);
}

void bust_lst_tap_button(u32 const pad, int const x0, int const y0, int const x1, int const y1) { bust_hit_add(BUST_HIT_PAD, (int)pad, x0, y0, x1, y1); }
void bust_lst_tap_slider(int const x, int const w, int const y0, int const y1, int const reach) { slider_target(g_lst.row->index, x, w, y0, y1, reach); }

void bust_lst_tap_row(int const x0, int const y0, int const x1, int const y1)
{
	bust_hit_insert(g_lst.mark, BUST_HIT_LIST, g_lst.row->index, x0, y0, x1, y1);
	g_lst.row_hit = true;
}

void bust_lst_clip_x(int const x0, int const x1)
{
	bust_gfx_set_clip_x(g_lst.r, x0, x1);
	bust_ui_set_clip_x(x0, x1);   /* the record cut alike: a strip's cells past the room are not off the frame */
}
void bust_lst_tap_swipe(int const x0, int const y0, int const x1, int const y1) { bust_hit_add(BUST_HIT_SWIPE, g_lst.row->index + 1, x0, y0, x1, y1); }

/* Row `i` by the look's style between x0 and x1 at y; false when it is the plain list's. */
static bool draw_styled(bust_fe_art const *const art, bust_renderer *const r, bust_look const *const look, bust_lst_row const *const row)
{
	g_lst.art = art;
	g_lst.r = r;
	g_lst.look = look;
	g_lst.row = row;
	g_lst.mark = bust_hit_mark();
	g_lst.row_hit = false;
	bool const drawn = bust_style_row(look->style, row);
	if (drawn && !g_lst.row_hit && !row->row->heading && !widget_of(row->row, BUST_FE_WIDGET_LEGEND)) {   /* the whole row, under the style's own */
		bust_hit_insert(g_lst.mark, BUST_HIT_LIST, row->index, row->x0, row->y, row->x1, row->y + row->pitch * row->units);
	}
	return drawn;
}

/* A binding's places (BUST_FE_WIDGET_KEYS): each `cell` wide from x, KEY_SEP apart with a 1-pixel line in the gap, its key
 * centred in font LIST_VALUE_FONT, a 2-pixel near-white line outlined in near black between them; the place in focus in the cursor's palette and
 * underlined in gold, the others in the list's. Each place is a target from ty0 to ty1 (BUST_HIT_OPTION, row | (place + 1) << 8). */
static void draw_keys(bust_fe_art const *const art, bust_renderer *const r, bust_fe_widget const *const kw, int const row, int const x, int const y,
	int const cell, int const ty0, int const ty1, bool const enabled)
{
	int const c1 = bust_ascifont_cell(LIST_VALUE_FONT);
	for (int k = 0; k < kw->choice_count; k++) {
		int const cx = x + k * (cell + KEY_SEP);
		char t[16];
		fit_text(kw->choices[k], cell - 4, LIST_VALUE_FONT, t, sizeof t);
		bool const on = k == kw->choice;
		int const pal = !enabled ? 4 : on ? 0 : 1, tw = bust_ascifont_width(t, LIST_VALUE_FONT), tx = cx + (cell - tw) / 2;
		if (bust_ui_add(BUST_UI_TEXT, "value", row, tx, y, tx + tw, y + c1, LIST_VALUE_FONT, pal, t)) {
			bust_ascifont_draw(&art->font, r, 0, 0, tx, y, t, LIST_VALUE_FONT, pal);
		}
		if (on && bust_ui_add(BUST_UI_MARK, "value.focus", row, cx + 2, y + c1 + 1, cx + cell - 2, y + c1 + 2, 0, 0, NULL)) {
			fill(r, cx + 2, y + c1 + 1, cell - 4, 1, 0xffd040u);
		}
		if (k > 0 && bust_ui_add(BUST_UI_MARK, "value.separator", row, cx - KEY_SEP / 2 - 2, y - 3, cx - KEY_SEP / 2 + 2, y + c1 + 3, 0, 0, NULL)) {
			fill(r, cx - KEY_SEP / 2 - 2, y - 3, 4, c1 + 6, 0x101010u);   /* a dark outline, then the line: clear of the TV noise behind */
			fill(r, cx - KEY_SEP / 2 - 1, y - 2, 2, c1 + 4, 0xf0f0f0u);
		}
		if (enabled) {
			bust_hit_add(BUST_HIT_OPTION, row | (k + 1) << 8, cx, ty0, cx + cell, ty1);
		}
	}
}

/* A row of n buttons of one width, `gap` apart, centred between x0 and x1 at y: words[k] on each with icon[k] before it (-1
 * none), the font 2 where they fit, else 1. Button `lit` (-1 none) on the lit plate, its words blinking with `blink`. Each
 * is a target: hit_kind with hit_index[k]. A missing word keeps its button's place. */
static void draw_buttons(bust_fe_art const *const art, bust_renderer *const r, char const *const *const words, int const *const icon, int const n,
	int const lit, bool const blink, int const x0, int const x1, int const y, u32 const ticks, bust_hit_kind const hit_kind,
	int const *const hit_index, char const *const role_row, char const *const *const roles)
{
	enum { BUTTONS_MAX = 3 };
	int const count = n < BUTTONS_MAX ? n : BUTTONS_MAX;
	int const gap = 8, most = count > 0 ? (x1 - x0 - gap * (count - 1)) / count : 0;
	int pw = 0, font = 2;
	for (int f = 2; f >= 1 && (pw == 0 || pw > most); f--) {
		font = f;
		pw = 0;
		for (int k = 0; k < count; k++) {
			int const iw = icon[k] >= 0 ? bust_fe_icon_width(icon[k]) : 0;
			int const content = words[k] ? (iw ? iw + 5 : 0) + bust_ascifont_width(words[k], f) : 0;
			pw = content + 28 > pw ? content + 28 : pw;
		}
	}
	pw = pw > most ? most : pw;
	/* each button's icon and word in its middle across (each half rounded down) and on its 16 lines (the rounding up) */
	enum { BUTTON_BOXES = 1 + 3 * BUTTONS_MAX };
	bust_ui_box box[BUTTON_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, BUTTON_BOXES);
	char word[BUTTONS_MAX][48];
	int button[BUTTONS_MAX] = { -1, -1, -1 };
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .gap = (s16)gap, .align_x = BUST_UI_CENTRE, .role = role_row }) {
		for (int k = 0; k < count; k++) {
			int const iw = icon[k] >= 0 ? bust_fe_icon_width(icon[k]) : 0;
			button[k] = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)pw, .min_h = 16,
				.gap = 5, .align_x = BUST_UI_MIDDLE, .align_y = BUST_UI_CENTRE_UP, .role = roles[k] });
			word[k][0] = 0;
			if (words[k] && words[k][0]) {
				fit_text(words[k], pw - 16 - (iw ? iw + 5 : 0), font, word[k], sizeof word[k]);
				if (iw) {
					bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)iw, .min_h = (s16)BUST_FE_ICON_H });
				}
				bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bust_ascifont_width(word[k], font),
					.min_h = (s16)bust_ascifont_cell(font) });
			}
			bust_ui_close(&t);
		}
	}
	bust_ui_tree_run(&t, x0, y, x1 - x0, 16);
	for (int k = 0; k < count; k++) {
		if (!word[k][0]) {
			continue;
		}
		bust_ui_box const *const p = &box[button[k]];
		int const px = p->x, iw = icon[k] >= 0 ? bust_fe_icon_width(icon[k]) : 0;
		bool const on = k == lit;
		char const *const role = p->role;
		int const pal = on && (!blink || (ticks & 32)) ? 0 : 1;
		if (bust_ui_plate(role, -1, px, p->y, px + pw, p->y + 16, true, BUST_UI_SIZE(BUST_UI_SHARED, BUST_UI_FIXED))) {
			if (art->opt_plate) {
				plate_pill(art, r, px, p->y, pw, on ? 0x50 : 0x28);
			} else {
				bust_tpl_pill(r, px, p->y, pw, 16, on ? BUST_TPL_BAND : BUST_TPL_PLATE);
			}
		}
		int c = p->child;
		if (iw) {
			bust_ui_box const *const o = &box[c];
			if (bust_ui_add(BUST_UI_ICON, role, -1, o->x, o->y, o->x + o->w, o->y + o->h, 0, 0, NULL)) {
				icon_draw(r, o->x, o->y, icon[k], true);
			}
			c = o->next;
		}
		bust_ui_box const *const o = &box[c];
		if (bust_ui_add(BUST_UI_TEXT, role, -1, o->x, o->y, o->x + o->w, o->y + o->h, font, pal, word[k])) {
			bust_ascifont_draw(&art->font, r, 0, 0, o->x, o->y, word[k], font, pal);
		}
		bust_hit_add(hit_kind, hit_index[k], px, p->y, px + pw, p->y + 16);
	}
}

/* A legend in the plain list: PLAY and STOP as two buttons either side of the row's middle, each one's icon; PLAY lit and
 * blinking while playing, else STOP lit. A tap is the pad's Cross or Triangle. */
static void draw_legend(bust_fe_art const *const art, bust_renderer *const r, bust_fe_widget const *const wd, int const x0, int const x1, int const y, u32 const ticks)
{
	char const *const words[2] = { wd->play ? bust_tr(wd->play) : NULL, wd->stop ? bust_tr(wd->stop) : NULL };
	static int const icon[2] = { BUST_FE_ICON_CONFIRM, BUST_FE_ICON_STOP };
	static int const hits[2] = { (int)BUST_PAD_CROSS, (int)BUST_PAD_TRIANGLE };
	static char const *const roles[2] = { "legend.play", "legend.stop" };
	draw_buttons(art, r, words, icon, 2, wd->playing ? 0 : 1, wd->playing, x0, x1, y, ticks, BUST_HIT_PAD, hits, "legend", roles);
}

/* A typed field (BUST_FE_WIDGET_FIELD) whose value's cell is at (x, y), c1 high: an opaque box FIELD_PAD_Y beyond the
 * cell above and below, its rim lit on the cursor's row, the text's end that fits inside, a caret after it while typed. */
enum { FIELD_PAD_X = 4, FIELD_PAD_Y = 3 };

/* The end of `text` that is at most `room` wide as `width` measures it, whole UTF-8 characters. */
static char const *field_tail(char const *text, int const room, int (*const width)(bust_renderer const *r, char const *t, int size), bust_renderer const *const r, int const size)
{
	while (*text && width(r, text, size) > room) {
		do {
			text++;
		} while (((unsigned char)*text & 0xc0) == 0x80);
	}
	return text;
}

static int field_width_face(bust_renderer const *const r, char const *const t, int const size) { return bust_font_text_width(r, BUST_TF_JAPANESE, t, size); }
static int field_width_menu(bust_renderer const *const r, char const *const t, int const size) { (void)r; (void)size; return bust_ascifont_width(t, LIST_VALUE_FONT); }

static void draw_field(bust_fe_art const *const art, bust_renderer *const r, bust_fe_widget const *const fw, int const row, int const x, int const y, int const c1,
	char const *const text, bool const sel, u32 const ticks)
{
	int const y0 = y - FIELD_PAD_Y, h = c1 + 2 * FIELD_PAD_Y, room = BUST_FE_FIELD_W - 2 * FIELD_PAD_X - 2;
	bool const face = bust_font_text_available(BUST_TF_JAPANESE);
	int const size = c1 + 2;
	char const *const tail = field_tail(text, room, face ? field_width_face : field_width_menu, r, size);
	if (!bust_ui_plate("field", row, x, y0, x + BUST_FE_FIELD_W, y0 + h, false, BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED))) {
		return;   /* recorded, not drawn */
	}
	u32 const rim = fw->choice ? 0xffd040u : sel ? 0xffffffu : 0x707070u;
	fill(r, x, y0, BUST_FE_FIELD_W, h, rim);
	fill(r, x + 1, y0 + 1, BUST_FE_FIELD_W - 2, h - 2, 0x101018u);
	int tw = 0;
	if (face) {
		tw = bust_font_text_width(r, BUST_TF_JAPANESE, tail, size);
		if (*tail) {
			/* the face's line starts a third of its size above its capitals: they are put on the cell's lines */
			bust_font_text_draw(r, BUST_TF_JAPANESE, tail, x + FIELD_PAD_X, y + (c1 - size) / 2 - size / 3, size, 0xf0f0f0u, 0xff000000u);
		}
	} else {
		tw = bust_ascifont_width(tail, LIST_VALUE_FONT);
		bust_ascifont_draw(&art->font, r, 0, 0, x + FIELD_PAD_X, y, tail, LIST_VALUE_FONT, sel ? 0 : 1);
	}
	if (fw->choice && (ticks / 30) % 2 == 0) {
		fill(r, x + FIELD_PAD_X + tw + 1, y0 + 2, 1, h - 4, 0xf0f0f0u);
	}
}

bool bust_fe_draw_list_flags(bust_fe_art const *const art, bust_renderer *const r, u32 const ticks, char const *title, bust_fe_list_row const *rows,
	int n, int cursor, unsigned const flags)
{
	return bust_fe_draw_list_look(art, r, ticks, title, NULL, rows, n, cursor, flags);
}

/* The tabs' bar: the names between the L1 and R1 icons, the open one on a plate, on the bottom bar's background. Names that do not fit scroll so that the
 * open one is in view with what fits round it. scripts/data/layout [list] tabs. */
static void draw_tabs(bust_fe_art const *const art, bust_renderer *const r, bust_fe_list_layout_t const *const l)
{
	s16 const *const tb = bust_layv("list.tabs");
	int const y = tb[0], lw = bust_fe_icon_width(BUST_FE_ICON_L1), rw = bust_fe_icon_width(BUST_FE_ICON_R1), n = g_tabs.count < BUST_FE_TABS_MAX ? g_tabs.count : BUST_FE_TABS_MAX;
	int const cur = g_tabs.current, w = bust_gfx_width(r);
	fill_blend(r, 0, tb[4], w, tb[5], 0x000000u, BUST_BLEND_AVG);   /* the bottom bar's background, its line under the names */
	fill_blend(r, 0, tb[4] + tb[5] - 1, w, 1, 0x0000ffu, BUST_BLEND_AVG);
	/* a row across the list: the L1 icon, the strip of names (each its padding either side, on a 16-line plate centred on
	 * the strip's height), the R1 icon; the names centred in the strip when they fit, else moved so the open one is in its
	 * middle, the strip's ends kept */
	enum { TAB_BOXES = 3 + 2 * BUST_FE_TABS_MAX + 2 };
	bust_ui_box box[TAB_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, TAB_BOXES);
	int strip = -1, li = -1, ri = -1, tab[BUST_FE_TABS_MAX];
	int along = 0, open_mid = 0;
	for (int i = 0; i < n; i++) {
		int const tw = bust_ascifont_width(bust_tr(g_tabs.names[i]), 1) + 2 * tb[3];
		open_mid = i == cur ? along + tw / 2 : open_mid;
		along += tw;
	}
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .gap = tb[3], .align_y = BUST_UI_CENTRE, .role = "tabs" }) {
		if (lw) {
			li = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)lw, .min_h = (s16)BUST_FE_ICON_H, .role = "tabs.l1" });
		}
		strip = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FILL), .dir = BUST_UI_ROW, .align_y = BUST_UI_CENTRE, .flags = BUST_UI_CLIP,
			.role = "tabs.strip" });
		for (int i = 0; i < n; i++) {
			tab[i] = bust_ui_open(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_FIXED), .min_h = 16, .pad = { tb[3], tb[3], 0, 0 },
				.align_y = BUST_UI_CENTRE, .role = "tabs.tab" });
			bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bust_ascifont_width(bust_tr(g_tabs.names[i]), 1),
				.min_h = (s16)bust_ascifont_cell(1), .role = "tabs.tab" });
			bust_ui_close(&t);
		}
		bust_ui_close(&t);
		if (rw) {
			ri = bust_ui_leaf(&t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)rw, .min_h = (s16)BUST_FE_ICON_H, .role = "tabs.r1" });
		}
	}
	bust_ui_tree_run(&t, l->x0, y, l->x1 - l->x0, tb[1]);
	int const x0 = box[strip].x, x1 = box[strip].x + box[strip].w, room = x1 - x0;
	if (along > room) {   /* too many: the open one in the middle, the ends kept; run again with the strip scrolled */
		int off = room / 2 - open_mid;
		off = off > 0 ? 0 : off < room - along ? room - along : off;
		box[strip].scroll = (s16)-off;
	} else {
		box[strip].align_x = BUST_UI_CENTRE;
	}
	bust_ui_tree_run(&t, l->x0, y, l->x1 - l->x0, tb[1]);
	if (li >= 0 && bust_ui_add(BUST_UI_ICON, "tabs.l1", -1, box[li].x, box[li].y, box[li].x + lw, box[li].y + BUST_FE_ICON_H, 0, 0, NULL)) {
		icon_draw(r, box[li].x, box[li].y, BUST_FE_ICON_L1, true);
	}
	if (li >= 0) {
		bust_hit_add(BUST_HIT_PAD, BUST_PAD_L1, l->x0 - 4, y, x0, y + tb[1]);
	}
	if (ri >= 0 && bust_ui_add(BUST_UI_ICON, "tabs.r1", -1, box[ri].x, box[ri].y, box[ri].x + rw, box[ri].y + BUST_FE_ICON_H, 0, 0, NULL)) {
		icon_draw(r, box[ri].x, box[ri].y, BUST_FE_ICON_R1, true);
	}
	if (ri >= 0) {
		bust_hit_add(BUST_HIT_PAD, BUST_PAD_R1, x1, y, l->x1 + 4, y + tb[1]);
	}
	for (int i = 0; i < n; i++) {
		bust_ui_box const *const p = &box[tab[i]], *const txt = &box[p->child];
		int const a = p->x, b = p->x + p->w;
		if (b <= x0 || a >= x1) {
			continue;
		}
		if (a < x0 || b > x1) {   /* cut by the strip's end: a mark that more is there, which opens it */
			int const mx = a < x0 ? x0 : x1 - 4;
			for (int k = 0; bust_ui_add(BUST_UI_MARK, "tabs.more", -1, mx, y + tb[1] / 2 - 3, mx + 4, y + tb[1] / 2 + 4, 0, 0, NULL) && k < 4; k++) {
				fill(r, a < x0 ? mx + 3 - k : mx + k, y + tb[1] / 2 - 3 + k, 1, 7 - 2 * k, 0xffd040u);
			}
			/* and "..." beside it, in the names' font, where the cut tab shows room for it: the arrowhead alone reads as a
			 * mark, not as more names */
			int const dw = bust_ascifont_width("...", 1), seen = (b > x1 ? x1 : b) - (a < x0 ? x0 : a);
			if (seen >= 4 + 2 + dw) {
				int const dx = a < x0 ? x0 + 4 + 2 : x1 - 4 - 2 - dw, dy = y + (tb[1] - bust_ascifont_cell(1)) / 2;
				if (bust_ui_add(BUST_UI_TEXT, "tabs.more", -1, dx, dy, dx + dw, dy + bust_ascifont_cell(1), 1, 1, "...")) {
					bust_ascifont_draw(&art->font, r, 0, 0, dx, dy, "...", 1, 1);
				}
			}
			bust_hit_add(BUST_HIT_TAB, i, a < x0 ? x0 : a, y, b > x1 ? x1 : b, y + tb[1]);
			continue;
		}
		char const *const name = bust_tr(g_tabs.names[i]);
		if (i == cur && !bust_ui_plate("tabs.tab", -1, a, p->y, b, p->y + 16, true, p->size)) {
			/* recorded, not drawn */
		} else if (i == cur && art->opt_plate) {
			plate_pill(art, r, a, p->y, b - a, 0x80);
		} else if (i == cur) {
			bust_tpl_pill(r, a, p->y, b - a, 16, BUST_TPL_BAND);
		}
		if (bust_ui_add(BUST_UI_TEXT, "tabs.tab", -1, txt->x, txt->y, txt->x + txt->w, txt->y + txt->h, 1, i == cur ? 0 : 1, name)) {
			bust_ascifont_draw(&art->font, r, 0, 0, txt->x, txt->y, name, 1, i == cur ? 0 : 1);
		}
		bust_hit_add(BUST_HIT_TAB, i, a, y, b, y + tb[1]);
	}
}

bool bust_fe_draw_list_look(bust_fe_art const *const art, bust_renderer *const r, u32 const ticks, char const *title, bust_look const *look,
	bust_fe_list_row const *const src_rows, int n, int cursor, unsigned const flags)
{
	if (!art || !bust_ascifont_ready(&art->font)) {
		return false;
	}
	/* the port's text in the disc's language (translate.h): the title, the labels and the values */
	static bust_fe_list_row tr_rows[128];
	bust_fe_list_row const *rows = src_rows;
	if (n <= 128) {
		for (int i = 0; i < n; i++) {
			tr_rows[i] = src_rows[i];
			tr_rows[i].label = bust_tr(src_rows[i].label);
			char const *const v = src_rows[i].value;
			if (v && v[0] == BUST_FE_VALUE_ICON && v[1]) {   /* the icon kept, the text after it translated */
				static char vbuf[128][48];
				snprintf(vbuf[i], sizeof vbuf[i], "%c%c%s", v[0], v[1], bust_tr(v + 2));
				tr_rows[i].value = vbuf[i];
			} else {
				tr_rows[i].value = v ? bust_tr(v) : NULL;
			}
		}
		rows = tr_rows;
	}
	title = title ? bust_tr(title) : NULL;
	/* a drawing space too narrow for the look's plates has the plain list */
	if (look && bust_look_v(look, "x")[1] - bust_look_v(look, "x")[0] > 0) {
		bust_fe_list_layout_t fit;
		list_layout(look, bust_gfx_width(r), bust_gfx_view_bottom(r), n, 0, false, &fit);
		if (!bust_look_opt(look, "plates", NULL) || fit.x1 - fit.x0 < bust_look_opt(look, "plates", NULL)[0]) {
			look = bust_look_opt(look, "plates", NULL) ? NULL : look;
		}
	}
	if (look && look->style[0] && !bust_style_ready(look->style)) {
		look = NULL;   /* its module is missing or failed: the plain list */
	}
	bool const styled = look && look->style[0];
	/* the list's bottom is the visible one (a frame narrower than 4:3 shows more below: app/view.h) */
	int w = bust_gfx_width(r), h = bust_gfx_view_bottom(r), ox = (w - 512) / 2;
	u16 const depth = fe_depth;
	fe_depth = 0;   /* over whatever the frame holds (a battle under the PC settings) */
	fill(r, 0, bust_gfx_view_top(r), w, h - bust_gfx_view_top(r), 0);
	if (art->menu_noise) {
		draw_noise_wide(art->menu_noise, r, w, ox, 0, h < 256 ? h : 256, (int)((ticks * 37u) & 0x7e), (int)((ticks * 91u) & 127),
			(ticks & 2) != 0, 0x80);
	}
	if (art->panel) {
		draw_band(art->panel, r, w, ox, 0);
		bust_fe_draw_help_button(art, r, ox, 0);
	}
	if (title && !draw_title_words(art, r, ox, 0, title)) {   /* the headers' own lettering when the title has it, else the menus' font */
		char t[48];
		s16 const *const tt = bust_layv("header.title");   /* centred, or (the Japanese band) from x, before its logo quarter */
		fit_text(title, tt[2] ? bust_lay_i("list.title", 1) : w - 24, 2, t, sizeof t);
		int const tx = tt[2] ? ox + tt[0] : w / 2 - bust_ascifont_width(t, 2) / 2, ty = bust_lay_i("list.title", 0);
		title_left_at(tx - ox);
		if (bust_ui_add(BUST_UI_TEXT, "title", -1, tx, ty, tx + bust_ascifont_width(t, 2), ty + bust_ascifont_cell(2), 2, 0, t)) {
			bust_ascifont_draw(&art->font, r, 0, 0, tx, ty, t, 2, 0);
		}
	}
	/* every row in the list's font: the main menu's lettering is the main menu's alone, placed by menu_layout */
	bust_fe_list_layout_t l;
	list_layout(look, w, h, n, cursor, false, &l);
	int const room = l.x1 - l.x0;
	/* one layout in every language: the value
	 * on its label's line at the right, the label in the room left of it (the value takes at most half the row); a label
	 * longer than that wraps to a second line, the row two units tall */
	int const vgap = bust_lay_i("list.value_gap", 0);
	/* each row takes one unit of the layout, a label alone that needs two lines two (its lines 18 apart); the layout scrolls
	 * by units */
	enum { LIST_MAX = 64 };
	u8 units[LIST_MAX];
	int unit0[LIST_MAX + 1], total = 0;
	if (n > LIST_MAX) {
		n = LIST_MAX;
	}
	int label_w = 0;   /* the widest setting's label, for a style's column */
	for (int i = 0; i < n; i++) {
		int const lw = rows[i].heading || (!rows[i].value && !rows[i].widget) ? 0 : bust_ascifont_width(rows[i].label, 2);   /* the settings', not a button's */
		label_w = lw > label_w ? lw : label_w;
	}
	label_w = g_widths.label_w[0] > label_w ? g_widths.label_w[0] : label_w;   /* the page's, every tab's: one column on all */
	int page_units = 1;   /* a style's page: its settings on one line or two */
	if (styled) {
		s16 const *const tx = bust_look_opt(look, "text", NULL);
		page_units = bust_style_units(look->style, room, tx ? tx[0] : 0, label_w, g_widths.label_w[1], g_widths.value_w[0], g_widths.slide_w[0]);
	}
	key_cells(rows, n);
	for (int i = 0; i < n; i++) {
		char lab[LIST_LINES_MAX][48];
		int const most = widget_of(&rows[i], BUST_FE_WIDGET_LINE) ? LIST_LINES_MAX : 2;   /* a question's line: a paragraph */
		units[i] = styled ? (u8)row_units(&rows[i], look, page_units) : (u8)(wrap_text(rows[i].label, row_label_room(&rows[i], room, vgap), 2, lab, most) + row_under(&rows[i], room, vgap));
		if (i > 0 && widget_of(&rows[i], BUST_FE_WIDGET_ANSWER) && widget_of(&rows[i - 1], BUST_FE_WIDGET_ANSWER)) {
			units[i] = 0;   /* on the first answer's line */
		}
		unit0[i] = total;
		total += units[i];
	}
	unit0[n] = total;
	int cur_unit = cursor >= 0 && cursor < n ? unit0[cursor] + units[cursor] - 1 : 0;
	list_layout(look, w, h, total, cur_unit, false, &l);
	int gap_px = 0;   /* the lines between rows: the style's `gap`, else the look's `row_gap` */
	if (!(styled && bust_style_gap(look->style, &gap_px)) && look && bust_look_opt(look, "row_gap", NULL)) {
		gap_px = bust_look_opt(look, "row_gap", NULL)[0];
	}
	l.pitch += gap_px > 0 && gap_px < 64 ? gap_px : 0;
	/* the rows' own gaps and a look's margins round its headings (above, below), scrolled with the rows */
	s16 const *margin = look ? bust_look_opt(look, "heading_gap", NULL) : NULL;
	int gap_at[LIST_MAX + 1], gaps = 0;
	for (int i = 0; i < n; i++) {
		gaps += rows[i].widget ? rows[i].widget->gap : 0;
		if (margin && i > 0) {
			gaps += (rows[i].heading ? margin[0] : 0) + (rows[i - 1].heading ? margin[1] : 0);
		}
		gap_at[i] = gaps;
	}
	/* the rows scroll by pixels in the band between the title (or the tabs' bar) and the bottom bar, cut at its lines; the
	 * view eases to keep a cursor that moved in view (a margin off a faded edge), a drag and the wheel move it at once, never
	 * pointing (the pointer would chase a scrolling row) */
	s16 const *const below = bust_look_v(look, "bottom"), *const sc = bust_layv("list.scroll");
	int const span = h - BUST_FE_BAR_H - below[0] - below[1] - l.top;
	/* a list a little too long closes up to fit, its pitch down to four fifths of its own (and the look's least): it scrolls
	 * only past that */
	int pitch = l.pitch;
	if (total > 1 && n > 0 && pitch * (total - 1) + gap_at[n - 1] - gap_at[0] > span) {
		int const least = bust_look_v(look, "pitch_min")[0] > pitch * 4 / 5 ? bust_look_v(look, "pitch_min")[0] : pitch * 4 / 5;
		int const fit = (span - (gap_at[n - 1] - gap_at[0])) / (total - 1);
		pitch = fit >= least ? fit : pitch;
	}
	l.pitch = pitch;
	int const clip0 = g_tabs.count ? bust_layv("list.tabs")[4] + bust_layv("list.tabs")[5] : bust_lay_i("list.view", 0), clip1 = h - BUST_FE_BAR_H;
	/* the rows a column from the list's top, each its pitch times its units under its own gap (its widget's, a heading's
	 * margins); laid out unscrolled for the view's sums (each row's y under the list's top, the view at 0), then again
	 * scrolled by the view */
	bust_ui_box slot[1 + LIST_MAX];
	bust_ui_tree st;
	bust_ui_tree_begin(&st, slot, 1 + LIST_MAX);
	BUST_UI_BOX(&st, { .dir = BUST_UI_COLUMN, .flags = BUST_UI_CLIP, .role = "list" }) {
		for (int i = 0; i < n; i++) {
			int const above = i ? gap_at[i] - gap_at[i - 1] : 0;
			bust_ui_leaf(&st, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)(above + pitch * units[i]), .pad = { 0, 0, (s16)above, 0 },
				.role = "list.row" });
		}
	}
	bust_ui_tree_run(&st, l.x0, l.top, l.x1 - l.x0, span);
	int row_y[LIST_MAX];
	for (int i = 0; i < n; i++) {
		row_y[i] = slot[1 + i].y + slot[1 + i].pad[2] - l.top;
	}
	int const last = n > 0 ? row_y[n - 1] + pitch * (units[n - 1] - 1) : 0, most = last > span ? last - span : 0;
	static char view_title[48];
	static int view_n = -1, view_cursor = -1, view_tab;
	static f32 view_at, view_to;
	static u32 view_ticks;
	bool const fresh = view_n != n || view_tab != g_tabs.current || strcmp(view_title, title ? title : "");
	if (fresh) {
		snprintf(view_title, sizeof view_title, "%s", title ? title : "");
		view_n = n;
		view_tab = g_tabs.current;
		view_cursor = -1;
		view_at = view_to = 0.0f;
	}
	if (cursor != view_cursor && cursor >= 0 && cursor < n) {
		if (!bust_hit_pointer_owns()) {   /* the pointer's cursor is where it points: the view stays */
			int const m = most > 0 ? sc[5] / 2 : 0, top = row_y[cursor], bot = top + pitch * (units[cursor] - 1);
			view_to = top - m < view_to ? (f32)(top - m) : bot + m > view_to + (f32)span ? (f32)(bot + m - span) : view_to;
		}
		view_cursor = cursor;
	}
	int const wheel = bust_hit_take_wheel(), drag = bust_hit_take_drag();
	view_to += (f32)(wheel * pitch - drag);
	view_at -= (f32)drag;
	view_to = view_to > (f32)most ? (f32)most : view_to < 0.0f ? 0.0f : view_to;
	view_at = view_at > (f32)most ? (f32)most : view_at < 0.0f ? 0.0f : view_at;
	if (fresh) {
		view_at = view_to;   /* a list opened shows its cursor at once */
	}
	for (u32 k = 0, steps = ticks - view_ticks > 8u ? 8u : ticks - view_ticks; k < steps; k++) {
		view_at += (view_to - view_at) * 0.3f;
	}
	view_ticks = ticks;
	if (view_at - view_to < 0.5f && view_to - view_at < 0.5f) {
		view_at = view_to;
	}
	int const scroll = (int)(view_at + 0.5f);
	if (bust_hit_cursor_hidden() || bust_hit_under_prompt()) {
		cursor = -1;   /* the pointer points at no row, or a prompt is over the list */
	}
	if (g_tabs.count) {
		draw_tabs(art, r, &l);
	}
	memset(g_sliders, 0, sizeof g_sliders);
	bust_gfx_set_clip_y(r, clip0, clip1);
	bust_hit_set_clip_y(clip0, clip1);
	g_list_area[0] = clip0;
	g_list_area[1] = clip1;
	bust_ui_set_clip(clip0, clip1);
	slot[0].scroll = (s16)scroll;
	bust_ui_tree_run(&st, l.x0, l.top, l.x1 - l.x0, span);
	g_list_begin = n > 0 ? slot[1].y + slot[1].pad[2] - 5 : clip1;
	g_list_end = n > 0 ? slot[n].y + slot[n].pad[2] + pitch * units[n - 1] : clip0;
	for (int i = 0; i < n; i++) {
		int const y = slot[1 + i].y + slot[1 + i].pad[2];
		if (y + pitch * units[i] <= clip0 || y - 5 >= clip1) {
			continue;   /* out of the band */
		}
		bust_fe_list_row const *const row = &rows[i];
		bool const sel = i == cursor;
		bust_fe_widget const *const legend = widget_of(row, BUST_FE_WIDGET_LEGEND);
		if (legend && !(cursor >= 0 && cursor < n && widget_of(&rows[cursor], BUST_FE_WIDGET_PICK))) {
			continue;   /* a pick's alone */
		}
		bust_lst_row const place = { row, i, l.x0, l.x1, y, l.pitch, units[i], label_w, g_widths.label_w[1], g_widths.value_w[0], g_widths.value_w[1], g_widths.slide_w[0], g_widths.slide_w[1], sel, ticks };
		if (styled && draw_styled(art, r, look, &place)) {
			continue;
		}
		if (legend) {
			draw_legend(art, r, legend, l.x0, l.x1, y, ticks);
			continue;
		}
		if (widget_of(row, BUST_FE_WIDGET_ANSWER)) {   /* a question's answers: one line of buttons from the first */
			if (i > 0 && widget_of(&rows[i - 1], BUST_FE_WIDGET_ANSWER)) {
				continue;
			}
			enum { ANSWERS_MAX = 3 };
			char const *words[ANSWERS_MAX];
			int icons[ANSWERS_MAX], hits[ANSWERS_MAX], k = 0, lit = -1;
			static char const *const roles[ANSWERS_MAX] = { "answer", "answer", "answer" };
			for (; k < ANSWERS_MAX && i + k < n && widget_of(&rows[i + k], BUST_FE_WIDGET_ANSWER); k++) {
				words[k] = rows[i + k].label;
				icons[k] = -1;
				hits[k] = i + k;
				lit = i + k == cursor ? k : lit;
			}
			draw_buttons(art, r, words, icons, k, lit, false, l.x0, l.x1, y, ticks, BUST_HIT_LIST, hits, "answers", roles);
			continue;
		}
		bool const q_line = widget_of(row, BUST_FE_WIDGET_LINE) != NULL;   /* a question's line: the list's colour, no target */
		int const pal = q_line ? 1 : !row->enabled ? 4 : sel ? 0 : 1;
		char lab[LIST_LINES_MAX][48], val[48];
		bool const under = row_under(row, room, vgap);
		int const lines = wrap_text(row->label, row_label_room(row, room, vgap), 2, lab, units[i] - under);
		int lw = 0;
		for (int k = 0; k < lines; k++) {
			if (bust_ascifont_width(lab[k], 2) > lw) {
				lw = bust_ascifont_width(lab[k], 2);
			}
		}
		val[0] = 0;
		int vbtn = -1, viw = 0;
		char const *vtext = row->value;
		if (vtext && vtext[0] == BUST_FE_VALUE_ICON && vtext[1]) {   /* a button icon before the value's text */
			vbtn = vtext[1] - 'A';
			vtext += 2;
			viw = bust_fe_button_icon(NULL, 0, 0, vbtn, false);
			if (viw) {
				viw += VALUE_ICON_GAP;
			}
		}
		bust_fe_widget const *const fw = widget_of(row, BUST_FE_WIDGET_FIELD);
		if (vtext && !fw) {
			fit_text(vtext, under ? room - viw : room - lw - vgap - viw, LIST_VALUE_FONT, val, sizeof val);
		}
		/* the value in font 1 (its cell centred on font 2's below) */
		bust_fe_widget const *const kw = widget_of(row, BUST_FE_WIDGET_KEYS);
		int const kcell = kw ? key_cell_w() : 0;
		int const vw = kw ? kw->choice_count * kcell + (kw->choice_count - 1) * KEY_SEP : fw ? BUST_FE_FIELD_W : bust_ascifont_width(val, LIST_VALUE_FONT);
		int const line = bust_lay_i("list.line", 0), line_gap = units[i] > 1 && l.pitch < line ? l.pitch : line, rh = l.pitch * units[i];
		int const c2 = bust_ascifont_cell(2), c1 = bust_ascifont_cell(LIST_VALUE_FONT);
		if (row->heading) {   /* a section heading: centred on the GAME page's section plate (the original's 240 wide, wider for a longer title) */
			s16 const *const hp = bust_layv("list.heading");
			int const hw = bust_ascifont_width(lab[0], 2), pw = hw + hp[0] > PLATE_W ? hw + hp[0] : PLATE_W;
			/* the plate centred on the frame, hp[1] above the row; the title in its middle (each half rounded down), on its
			 * 16 lines (rounded up) */
			bust_ui_box hb[3];
			bust_ui_tree ht;
			bust_ui_tree_begin(&ht, hb, 3);
			BUST_UI_BOX(&ht, { .role = "heading" }) {
				BUST_UI_BOX(&ht, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)pw, .min_h = 16, .floating = BUST_UI_ON_ROOT, .anchor = BUST_UI_ANCHOR(1, 0),
					.fy = (s16)-hp[1], .align_x = BUST_UI_MIDDLE, .align_y = BUST_UI_CENTRE_UP, .role = "heading" }) {
					bust_ui_leaf(&ht, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)hw, .min_h = (s16)c2, .role = "heading" });
				}
			}
			bust_ui_tree_run(&ht, 0, y, w, rh);
			bust_ui_box const *const pl = &hb[1], *const tx = &hb[2];
			/* the plate darker and the title in the bright palette */
			if (!bust_ui_plate("heading", i, pl->x, pl->y, pl->x + pl->w, pl->y + 16, true, BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_FIXED))) {
				/* recorded, not drawn */
			} else if (art->opt_plate) {
				plate_pill(art, r, pl->x, pl->y, pw, 0x50);
			} else {
				bust_tpl_pill(r, pl->x, pl->y, pw, 16, BUST_TPL_BAND);   /* no disc art: the plate's shape */
			}
			if (bust_ui_add(BUST_UI_TEXT, "heading", i, tx->x, tx->y, tx->x + hw, tx->y + c2, 2, 0, lab[0])) {
				bust_ascifont_draw(&art->font, r, 0, 0, tx->x, tx->y, lab[0], 2, 0);
			}
			continue;
		}
		/* the row's box from the list's left; in it the label's lines from its left 2 lower and line_gap apart (with no value
		 * centred on the frame, each line in the middle, each half rounded down; the menus' lettering a line 16 high at the
		 * row's top), the mark 9 left of them, the value at the right on the label's line (its cell centred on font 2's, the
		 * button icon before it centred on its cell) or under the label's lines */
		enum { ROW_BOXES = 8 + LIST_LINES_MAX };
		bust_ui_box rb[ROW_BOXES];
		bust_ui_tree rt;
		bust_ui_tree_begin(&rt, rb, ROW_BOXES);
		int col = -1, line_box[LIST_LINES_MAX] = { -1, -1, -1, -1, -1, -1 }, vi = -1, vt = -1;
		BUST_UI_BOX(&rt, { .dir = BUST_UI_ROW, .pad = { (s16)l.x0, 0, 0, 0 }, .role = "row" }) {
			BUST_UI_BOX(&rt, { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)(l.x1 - l.x0), .min_h = (s16)rh, .dir = BUST_UI_COLUMN, .role = "list.row" }) {
				col = bust_ui_open(&rt, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_CONTENT), .dir = BUST_UI_COLUMN, .gap = (s16)(line_gap - c2),
					.pad = { 0, 0, 2, 0 }, .align_x = row->value ? BUST_UI_START : BUST_UI_MIDDLE, .floating = row->value ? BUST_UI_IN_FLOW : BUST_UI_ON_ROOT,
					.anchor = BUST_UI_ANCHOR(1, 0), .role = "label" });
				for (int k = 0; k < lines; k++) {
					line_box[k] = bust_ui_leaf(&rt, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)bust_ascifont_width(lab[k], 2),
						.min_h = (s16)c2, .role = "label" });
				}
				if (row->marked) {
					bust_ui_leaf(&rt, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 4, .min_h = 7, .floating = BUST_UI_ON_PARENT, .fx = -9,
						.fy = (s16)(2 + (c2 - 7) / 2), .role = "mark" });
				}
				bust_ui_close(&rt);
				if (viw || val[0] || fw) {
					BUST_UI_BOX(&rt, { .size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_FIXED), .min_h = (s16)c1, .dir = BUST_UI_ROW, .gap = VALUE_ICON_GAP, .align_y = BUST_UI_CENTRE,
						.floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(2, 0), .fy = (s16)((c2 - c1) / 2 + (under ? line * lines : 0) + 2), .role = "value" }) {
						if (viw) {
							vi = bust_ui_leaf(&rt, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)(viw - VALUE_ICON_GAP), .min_h = (s16)BUST_FE_ICON_H,
								.role = "value" });
						}
						vt = bust_ui_leaf(&rt, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)vw, .min_h = (s16)c1, .role = "value" });
					}
				}
			}
		}
		bust_ui_tree_run(&rt, 0, y, w, rh);
		bust_ui_box const *const lc = &rb[col];
		for (int k = 0; k < lines; k++) {
			bust_ui_box const *const o = &rb[line_box[k]];
			if (bust_ui_add(BUST_UI_TEXT, "label", i, o->x, o->y, o->x + o->w, o->y + c2, 2, pal, lab[k])) {
				bust_ascifont_draw(&art->font, r, 0, 0, o->x, o->y, lab[k], 2, pal);
			}
		}
		if (row->marked) {   /* a gold arrowhead before the label's first line, 4 wide and 7 high */
			bust_ui_box const *const o = &rb[rb[col].last];
			for (int k = 0; k < 4; k++) {
				fill(r, o->x + k, o->y + k, 1, 7 - 2 * k, 0xffd040u);
			}
		}
		if (row->needed && line_box[0] >= 0) {   /* a gold star after the label's first line, 5 x 5: a shader in force needs the value */
			bust_ui_box const *const o = &rb[line_box[0]];
			int const sx = o->x + o->w + 3, sy = o->y + (c2 - 5) / 2;
			if (bust_ui_add(BUST_UI_MARK, "needed", i, sx, sy, sx + 5, sy + 5, 0, 0, NULL)) {
				static s8 const star[5][2] = { { 2, 1 }, { 0, 5 }, { 1, 3 }, { 1, 1 }, { 0, 1 } };   /* each line's first x and width */
				for (int k = 0; k < 5; k++) {
					fill(r, sx + star[k][0], sy + k, star[k][1], 1, 0xffd040u);
				}
				fill(r, sx + 3, sy + 3, 1, 1, 0xffd040u);   /* the two legs' right halves */
				fill(r, sx + 4, sy + 4, 1, 1, 0xffd040u);
			}
		}
		bust_ui_box const *const rw = &rb[1];
		if (!q_line) {
			bust_hit_add(BUST_HIT_LIST, i, (row->value ? rw->x : lc->x) - 10, y - 5, (row->value ? rw->x + rw->w : lc->x + lc->w) + 12, y - 5 + rh);
		}
		if (widget_of(row, BUST_FE_WIDGET_SLIDER)) {
			draw_slider(r, i, l.x1, y + 2 + bust_ascifont_cell(2) / 2 + (under ? bust_lay_i("list.line", 0) * lines : 0), row->widget->permille, sel);
		}
		if (vi >= 0) {
			bust_fe_button_icon(r, rb[vi].x, rb[vi].y, vbtn, true);
		}
		if (kw && vt >= 0) {
			draw_keys(art, r, kw, i, rb[vt].x, rb[vt].y, kcell, y - 5, y - 5 + rh, row->enabled);
		} else if (fw && vt >= 0) {
			draw_field(art, r, fw, i, rb[vt].x, rb[vt].y, c1, vtext ? vtext : "", sel, ticks);
		} else if (val[0]) {
			bust_ui_box const *const o = &rb[vt];
			if (bust_ui_add(BUST_UI_TEXT, "value", i, o->x, o->y, o->x + vw, o->y + c1, LIST_VALUE_FONT, pal, val)) {
				bust_ascifont_draw(&art->font, r, 0, 0, o->x, o->y, val, LIST_VALUE_FONT, pal);
			}
		}
	}
	bust_gfx_set_clip_y(r, 0, 0);
	bust_hit_set_clip_y(0, 0);
	bust_ui_set_clip(0, 0);
	int const page = span / pitch > 1 ? span / pitch - 1 : 1;
	if (scroll > 0) {
		scroll_cue(r, clip0, true, -page, scroll);
	}
	if (scroll < most) {
		scroll_cue(r, clip1, false, page, most - scroll);
	}
	if (!(flags & BUST_FE_LIST_NO_BAR)) {
		bust_fe_draw_bar(art, r, NULL);
	}
	if (flags & BUST_FE_LIST_APPLY) {
		draw_band_button(art, r, ticks, bust_text("bar.apply"), true, false);
	} else if (flags & BUST_FE_LIST_BENCHMARK) {
		draw_band_button(art, r, ticks, bust_text("bar.benchmark"), false, (flags & BUST_FE_LIST_BAND_OFF) != 0);
	}
	fe_depth = depth;
	return true;
}
