/* loading_page.c — see loading_page.h. Coordinates are the original's 512 x 256 screen. */
#include "loading_page.h"

#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../game/exe.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "../script/content.h"
#include "../script/layout.h"
#include "font_text.h"
#include "template.h"
#include "translate.h"
#include "upload.h"

/* The page's word and its two columns, read from the executable once for a region and a language: the page opens in the
 * pass that leaves a screen, and the executable is not held between loads (bust_assets_drop_files), so reading it there
 * again would hold that pass for the file's read. NULL: an edition without the tables, or no executable. */
typedef struct {
	bool read, have;
	int region, lang;
	char word[sizeof ((bust_loading_page *)0)->word];
	int word_col, num_col;
} page_words;

static page_words const *words_of(bust_assets *const a)
{
	static page_words w;
	int const region = (int)bust_region_get(), l = bust_lang();
	if (!w.read || w.region != region || w.lang != l) {
		memset(&w, 0, sizeof w);
		w.read = true;
		w.region = region;
		w.lang = l;
		bust_exe exe;
		if (bust_edition_get()->lang_tables && bust_exe_open(&exe, a)) {
			bust_exe_string(&exe, bust_exe_ptr(&exe, 0x80055824u + 4u * (u32)l), w.word, sizeof w.word);
			w.word_col = bust_exe_u8(&exe, 0x80059b84u + (u32)l);
			w.num_col = bust_exe_u8(&exe, 0x80059b8cu + (u32)l);
			if (w.num_col < w.word_col + (int)strlen(w.word) || w.num_col > 58) {
				w.word[0] = 0;
			}
			w.have = true;
		}
	}
	return w.have ? &w : NULL;
}

void bust_loading_page_words(bust_assets *const a) { (void)words_of(a); }

bool bust_loading_page_open(bust_loading_page *const lp, bust_assets *const a, bust_renderer *const r, char const *const tex_path_p1,
	char const *const tex_path_p2, int const dancer_p1, int const dancer_p2, int const round)
{
	memset(lp, 0, sizeof *lp);
	char const *const paths[2] = { tex_path_p1, tex_path_p2 };
	for (int p = 0; p < 2; p++) {
		bust_archive *const ar = paths[p] && paths[p][0] ? bust_assets_archive(a, paths[p]) : NULL;
		lp->art[p] = bust_upload_entry(r, ar, 0, &lp->art_w[p], &lp->art_h[p]);
		lp->name[p] = bust_upload_entry(r, ar, 1, &lp->name_w[p], &lp->name_h[p]);
		lp->label[p] = bust_upload_entry(r, ar, 2, NULL, NULL);
		bust_gfx_lettering(r, lp->name[p]);
		bust_gfx_lettering(r, lp->label[p]);
	}
	lp->dancer[0] = dancer_p1;
	lp->dancer[1] = dancer_p2;
	lp->round = round;
	lp->frames = BUST_LOADING_PAGE_FRAMES;
	lp->active = true;
	/* loading_screen_step 0x8003b5f0..0x8003b658: text_put (0x8001ea68: column, row 2, string) of the language's word at the
	 * column 0x80059b84[language], then of the round's string (0x80059b54[round], " 1".."12") at 0x80059b8c[language] */
	page_words const *const w = words_of(a);
	if (w) {
		snprintf(lp->word, sizeof lp->word, "%s", w->word);
		lp->word_col = w->word_col;
		lp->num_col = w->num_col;
	}
	return lp->art[0] || lp->art[1];
}

void bust_loading_page_open_plain(bust_loading_page *const lp)
{
	memset(lp, 0, sizeof *lp);
	lp->plain = true;
	lp->round = -1;
	lp->announce = 4;
	lp->active = true;
}

void bust_loading_page_close(bust_loading_page *const lp, bust_renderer *const r)
{
	for (int p = 0; p < 2; p++) {
		if (lp->art[p]) {
			bust_gfx_free_texture(r, lp->art[p]);
		}
		if (lp->name[p]) {
			bust_gfx_free_texture(r, lp->name[p]);
		}
		if (lp->label[p]) {
			bust_gfx_free_texture(r, lp->label[p]);
		}
	}
	memset(lp, 0, sizeof *lp);
}

/* An opaque textured quad over corners (x0, y0)..(x1, y1), uv (u0, v0)..(u1, v1) (u0 > u1 mirrors). */
static void quad(bust_renderer *const r, int const ox, u32 const tex, u32 const row, int const x0, int const y0, int const x1, int const y1, int const u0, int const v0, int const u1, int const v1)
{
	if (!tex) {
		return;
	}
	bust_poly p;
	bust_poly_quad(&p, (f32)(ox + x0), (f32)y0, (f32)(ox + x1), (f32)y1);
	bust_poly_window(&p, tex, row, (f32)u0, (f32)v0, (f32)u1, (f32)v1);
	bust_gfx_submit(r, &p);
}

/* POLY_G4: black at corners 0 and 2, white at 1 and 3 (strip order). */
static void gradient(bust_renderer *const r, int const ox, int const x[4], int const y[4])
{
	bust_poly p;
	memset(&p, 0, sizeof p);
	p.nverts = 4;
	p.double_sided = true;
	p.blend = BUST_BLEND_OPAQUE;
	static int const ring[4] = { 0, 1, 3, 2 };
	for (int k = 0; k < 4; k++) {
		int const s = ring[k];
		p.x[k] = (f32)(ox + x[s]); p.y[k] = (f32)y[s];
		u8 const c = (s & 1) ? 0xff : 0;
		p.r[k] = p.g[k] = p.b[k] = c;
	}
	bust_gfx_submit(r, &p);
}

static void draw_text(bust_loading_page const *lp, bust_renderer *r, bust_ascifont const *font);

/* The dancer's name centre on the page for player `side` (its [dancer] loading_name_x). */
static int name_x(int const dancer, int const side)
{
	bust_char_def const *const c = dancer >= 0 && dancer < BUST_ROSTER_MAX ? bust_content_character(bust_roster_codes[dancer]) : NULL;
	return c ? c->loading_name_x[side] : bust_lay_i("loading.name_x", side);
}

void bust_loading_page_template(bust_loading_page *const lp, bool const hold)
{
	lp->tpl = true;
	lp->plain = false;
	lp->frames = hold ? 2 * bust_region_hz() : 0;   /* 2 s of game frames */
}

static char const *page_name(int const dancer)
{
	bust_char_def const *const c = dancer >= 0 && dancer < BUST_ROSTER_MAX ? bust_content_character_id(dancer) : NULL;
	return c && c->name[0] ? c->name : dancer >= 0 && dancer < BUST_ROSTER_MAX ? bust_roster_codes[dancer] : "?";
}

/* the template page's three lines: x centre, the lines' y and the sizes (layout [loading] tpl) */
static void tpl_lines(bust_renderer const *const r, s16 const **const t, int *const cx)
{
	*t = bust_layv("loading.tpl");
	*cx = bust_gfx_width(r) / 2;
}

void bust_loading_page_draw_text(bust_loading_page const *const lp, bust_renderer *const r)
{
	if (!lp->active || !lp->tpl || bust_font_text_available(BUST_TF_DISPLAY)) {
		return;
	}
	s16 const *t;
	int cx;
	tpl_lines(r, &t, &cx);
	int const room = bust_gfx_width(r) - 16, m = t[5];
	bust_tpl_text(r, m, t[0] + t[3] / 3, page_name(lp->dancer[0]), 3, BUST_TPL_GOLD);   /* player 1 at the left margin */
	bust_tpl_text_centred(r, cx, t[1] + t[4] / 3, bust_tr_text("loading.vs"), 2, BUST_TPL_TEXT, room);
	bust_tpl_text(r, bust_gfx_width(r) - m - bust_tpl_text_width(page_name(lp->dancer[1]), 3), t[2] + t[3] / 3, page_name(lp->dancer[1]), 3,
		BUST_TPL_RED);   /* player 2 at the right one */
}

void bust_loading_page_draw(bust_loading_page const *const lp, bust_renderer *const r, bust_ascifont const *const font)
{
	if (!lp->active) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	if (lp->tpl) {   /* the static, the names in the Display face (else bust_loading_page_draw_text) */
		bust_tpl_backdrop(r, bust_gfx_width(r), bust_gfx_height(r));
		s16 const *t;
		int cx;
		tpl_lines(r, &t, &cx);
		/* player 1's name from the left margin, player 2's to the right one, vs. between */
		int const m = t[5], w2 = bust_font_text_width(r, BUST_TF_DISPLAY, page_name(lp->dancer[1]), t[3]);
		bust_font_text_draw(r, BUST_TF_DISPLAY, page_name(lp->dancer[0]), m, t[0], t[3], BUST_TPL_GOLD, 0x000000u);
		bust_font_text_draw_centred(r, BUST_TF_DISPLAY, bust_tr_text("loading.vs"), cx, t[1], t[4], BUST_TPL_TEXT, 0x000000u);
		bust_font_text_draw(r, BUST_TF_DISPLAY, page_name(lp->dancer[1]), bust_gfx_width(r) - m - w2, t[2], t[3], BUST_TPL_RED, 0x000000u);
		return;
	}
	if (lp->plain) {   /* NOW LOADING... in font 2 */
		s16 const *const pl = bust_layv("loading.plain");
		if (font && bust_ascifont_ready(font)) {
			bust_ascifont_draw(font, r, ox, bust_gfx_origin_y(r), pl[0], pl[1], bust_label_raw("loading.now"), 2, 0);
		}
		return;
	}
	/* the letterbox tiles (OT 0xfff: drawn first; scripts/data/layout [loading]) */
	s16 const *const tl = bust_layv("loading.tiles");
	for (int k = 0; k < 3; k++) {
		bust_gfx_draw_rect(r, ox, tl[2 * k], 0x200, tl[2 * k + 1], 0xff000000u);
	}
	s16 const *const d = bust_layv("loading.dy"), *const lb = bust_layv("loading.label_bottom"), *const lc = bust_layv("loading.label_centre");
	s16 const *const ga = bust_layv("loading.grad2"), *const gb = bust_layv("loading.grad1"), *const ny = bust_layv("loading.name_y");
	s16 const *const a2 = bust_layv("loading.art2"), *const a1 = bust_layv("loading.art1");
	int const dy = d[0], ndy = d[1];
	/* OT slot 0, in the reverse of the order the page adds them: the bottom label */
	quad(r, ox, lp->label[1], 0, lb[0], lb[1], lb[0] + lb[2], lb[1] + lb[3], 0, 0, lb[2], lb[3]);
	int const g2x[4] = { ga[0], ga[1], ga[2], ga[3] }, g2y[4] = { ga[4] + dy, ga[5] + dy, ga[6] + dy, ga[7] + dy };
	int const g1x[4] = { gb[0], gb[1], gb[2], gb[3] }, g1y[4] = { gb[4] + dy, gb[5] + dy, gb[6] + dy, gb[7] + dy };
	gradient(r, ox, g2x, g2y);
	gradient(r, ox, g1x, g1y);
	/* the centre label */
	quad(r, ox, lp->label[0], 0, lc[0] - lc[2] / 2, lc[1] - lc[3] / 2, lc[0] + lc[2] / 2, lc[1] + lc[3] / 2, 0, 0, lc[2], lc[3]);
	/* player 2's name (palette row 0) centred on the dancer's loading_name_x */
	int cx2 = name_x(lp->dancer[1], 1), w = lp->name_w[1], h = lp->name_h[1];
	quad(r, ox, lp->name[1], 0, cx2 - w / 2, ny[1] + ndy, cx2 - w / 2 + w, ny[1] + ndy + h, 0, 0, w, h);
	/* player 2's art, mirrored: an FT4 from its right edge leftwards (the GPU leaves out its last row and column) */
	w = lp->art_w[1]; h = lp->art_h[1];
	quad(r, ox, lp->art[1], 0, a2[0] - w, a2[1] + dy, a2[0], a2[1] + dy + h - 1, w, 0, 0, h - 1);
	/* player 1's name (palette row 1) centred on the dancer's loading_name_x */
	int const cx1 = name_x(lp->dancer[0], 0);
	w = lp->name_w[0]; h = lp->name_h[0];
	quad(r, ox, lp->name[0], 1, cx1 - w / 2, ny[0] + ndy, cx1 - w / 2 + w, ny[0] + ndy + h, 0, 0, w, h);
	/* player 1's art */
	quad(r, ox, lp->art[0], 0, a1[0], a1[1] + dy, a1[0] + lp->art_w[0], a1[1] + dy + lp->art_h[0], 0, 0, lp->art_w[0], lp->art_h[0]);
	draw_text(lp, r, font);
}

static void draw_text(bust_loading_page const *const lp, bust_renderer *const r, bust_ascifont const *const font)
{
	if (!lp->active || lp->round < 0 || !font) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	char n[16];
	int const pal = bust_art_ja() ? 4 : 0;   /* the Japanese loader's palette 4 (0x80038200) */
	s16 const *const st = bust_layv("loading.stage");
	if (lp->word[0]) {
		/* the text row from x 0: a blank column advances 9, the word its glyphs (text_measure), the round's string is "%2d" */
		snprintf(n, sizeof n, "%2d", lp->round + 1);
		int const wx = 9 * lp->word_col;
		int const nx = wx + bust_ascifont_width(lp->word, 2) + 9 * (lp->num_col - lp->word_col - (int)strlen(lp->word));
		bust_ascifont_draw(font, r, ox, 0, wx, st[2], lp->word, 2, pal);
		bust_ascifont_draw(font, r, ox, 0, nx, st[2], n, 2, pal);
		return;
	}
	/* "STAGE" and the round string " n" in font 2 at y 16 (the digit at x 456) */
	snprintf(n, sizeof n, "%d", lp->round + 1);
	bust_ascifont_draw(font, r, ox, 0, st[0], st[2], bust_label_raw("loading.stage"), 2, pal);
	bust_ascifont_draw(font, r, ox, 0, st[1], st[2], n, 2, pal);
}

/* A dancer's name cue (0 without content). */
static u16 name_cue(int const dancer, int const variant)
{
	if (dancer < 0 || dancer >= BUST_ROSTER_MAX) {
		return 0;
	}
	bust_char_def const *const c = bust_content_character(bust_roster_codes[dancer]);
	return c ? c->announce[variant & 1] : 0;
}

int bust_loading_page_announce(bust_loading_page *const lp, bool const busy)
{
	if (!lp || !lp->active || lp->announce >= 4) {
		return -1;
	}
	if (lp->announce > 0 && busy) {
		return -1;
	}
	int cue = -1;
	switch (lp->announce) {
	case 0: cue = name_cue(lp->dancer[0], 0); break;
	case 1: cue = BUST_LOADING_VERSUS_CUE; break;
	case 2: {
		int const d = lp->dancer[1];
		bust_char_def const *const cd = d >= 0 && d < BUST_ROSTER_MAX ? bust_content_character(bust_roster_codes[d]) : NULL;
		int const variant = d != lp->dancer[0] && cd ? cd->announce_p2 : 1;   /* ROBO's and PET's: the first cue */
		cue = name_cue(d, variant);
		break;
	}
	default: break;   /* 3: the last cue has ended */
	}
	lp->announce++;
	if (cue == 0) {
		lp->announce = 4; return -1;
	}
	return cue;
}

bool bust_loading_page_done(bust_loading_page const *const lp)
{
	if (lp && lp->active && lp->tpl) {
		return lp->frames <= 0;   /* the template page: its 2 s (or none), then as long as the load */
	}
	return !lp || !lp->active || lp->announce >= 4;   /* the port's: no longer than the announcer (the load is done before) */
}
