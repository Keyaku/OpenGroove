/* template.c — see template.h. */
#include "template.h"

#include <math.h>
#include <string.h>

#include "../script/layout.h"
#include "../script/menu.h"
#include "font_text.h"
#include "hud.h"
#include "translate.h"
#include "ui_font.h"

static char const *label(char const *const id, bool const translate)
{
	static char text[8][64];
	static int next;
	bdat const *const f = bust_data_file("labels");
	int const sec = f ? bdat_section(f, "labels") : -1, col = sec >= 0 ? bdat_column(f, sec, "text") : -1;
	for (int i = 0; col >= 0 && i < bdat_rows(f, sec); i++) {
		char name[48];
		if (!bdat_row_text(f, sec, i, 0, name, sizeof name) || strcmp(name, id)) {
			continue;
		}
		char *const out = text[next = (next + 1) & 7];   /* a few results stay valid at once */
		if (!bdat_row_text(f, sec, i, col, out, sizeof text[0])) {
			break;
		}
		return translate ? bust_tr(out) : out;
	}
	return id;
}

char const *bust_label(char const *const id) { return label(id, true); }

char const *bust_label_or(char const *const id, char const *const word)
{
	char const *const t = bust_label(id);
	return t != id ? t : bust_tr(word);
}

char const *bust_label_raw(char const *const id) { return label(id, false); }

char const *bust_label_disc(char const *const id, char const *const word)
{
	char const *t = label(id, false);
	return t != id ? t : word;
}

/* The disc font's accent codes after a letter (translate.h): the built-in font has no accents and leaves them out. */
static bool accent(char c) { return c == '}' || c == '~' || c == '`' || c == '^' || c == '{' || c == '|'; }

int bust_tpl_text_width(char const *text, int const scale)
{
	int n = 0;
	for (; *text; text++) {
		n += !accent(*text);
	}
	return n * 6 * scale;
}

void bust_tpl_rect(bust_renderer *const r, int const x, int const y, int const w, int const h, u32 const rgb)
{
	if (w <= 0 || h <= 0) {
		return;
	}
	if (bust_gfx_ended(r)) {
		bust_gfx_draw_rect(r, x, y, w, h, rgb); return;
	}
	bust_poly p;
	bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	bust_poly_flat(&p, (u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb, 0);
	bust_gfx_submit(r, &p);
}

void bust_tpl_text(bust_renderer *const r, int x, int const y, char const *text, int scale, u32 const rgb)
{
	/* the open pixel font (FONTS.md), monospaced at the same 6-unit cell a scale: a textured polygon, so only in a frame
	 * still open (after its end, the built-in font's rectangles) */
	if (!bust_gfx_ended(r) && bust_font_text_available(BUST_TF_PIXEL)) {
		char plain[128];
		size_t n = 0;
		for (char const *t = text; *t; t++) {
			if (n + 1 >= sizeof plain) {
				break;
			}
			if (!accent(*t)) {
				plain[n++] = *t;
			}
		}
		plain[n] = 0;
		bust_text_log_edge(plain, x, x + bust_tpl_text_width(text, scale) - 1, bust_gfx_width(r));
		if (bust_font_text_draw(r, BUST_TF_PIXEL, plain, x, y, 6 * (scale > 0 ? scale : 1), rgb & 0xffffffu, 0x000000u)) {
			return;
		}
	}
	for (; *text; text++) {
		if (accent(*text)) {
			continue;
		}
		scale = scale > 0 ? scale : 1;
		u8 const *const g = bust_hud_glyph5x7(*text);
		for (int col = 0; col < 5; col++) {
			int row = 0;
			while (row < 7) {
				if (!(g[col] & (1 << row))) {
					row++;
					continue;
				}
				int run = 1;   /* a column's run of set pixels as one rectangle */
				while (row + run < 7 && (g[col] & (1 << (row + run)))) {
					run++;
				}
				bust_tpl_rect(r, x + col * scale, y + row * scale, scale, run * scale, rgb);
				row += run;
			}
		}
		x += 6 * scale;
	}
}

void bust_tpl_text_centred(bust_renderer *const r, int const cx, int y, char const *const text, int scale, u32 const rgb, int const room)
{
	while (scale > 1 && room > 0 && bust_tpl_text_width(text, scale) > room) {
		scale--;
	}
	bust_tpl_text(r, cx - bust_tpl_text_width(text, scale) / 2, y, text, scale, rgb);
}

void bust_tpl_frame(bust_renderer *const r, int x, int y, int const w, int const h, u32 const fill, u32 const stroke, int const thick)
{
	if (w <= 0 || h <= 0) {
		return;
	}
	if (thick > 0) {
		bust_tpl_rect(r, x, y, w, h, stroke);
		if (w > 2 * thick && h > 2 * thick) {
			bust_tpl_rect(r, x + thick, y + thick, w - 2 * thick, h - 2 * thick, fill);
		}
	} else {
		bust_tpl_rect(r, x, y, w, h, fill);
	}
}

/* The static: STATIC_FRAMES generated frames of grey noise, STATIC_W x STATIC_H texels, one texel a console unit as the
 * original's noise texture (the menus' noise: MODESEL.DFS entries 2 / 3), shown in turn and tiled over the frame. */
enum {
	STATIC_W = 128,
	STATIC_H = 128,
	STATIC_FRAMES = 4,
};
static bust_renderer *g_static_r;
static u32 g_static[STATIC_FRAMES];

static void static_make(bust_renderer *const r)
{
	u32 seed = 0x9e3779b9u;
	for (int k = 0; k < STATIC_FRAMES; k++) {
		bust_texture t;
		memset(&t, 0, sizeof t);
		t.w = STATIC_W; t.h = STATIC_H; t.direct = true;
		t.rgba = bust_alloc((size_t)STATIC_W * STATIC_H * 4);
		if (!t.rgba) {
			return;
		}
		for (int y = 0; y < STATIC_H; y++) {
			seed = seed * 1664525u + 1013904223u;
			int const line = (int)(seed >> 28) - 8;   /* a line's own brightness, as a TV's */
			for (int x = 0; x < STATIC_W; x++) {
				seed = seed * 1664525u + 1013904223u;
				int const v = 24 + (int)((seed >> 24) * 56 / 255) + line;   /* dim: the menus are read over it */
				u8 *o = t.rgba + ((size_t)y * STATIC_W + x) * 4;
				o[0] = o[1] = o[2] = (u8)(v < 0 ? 0 : v); o[3] = 255;
			}
		}
		g_static[k] = bust_gfx_upload_texture(r, &t);
		bust_texture_free(&t);
	}
	g_static_r = r;
}

static u32 g_static_clock;
void bust_tpl_set_clock(u32 const frames) { g_static_clock = frames; }

void bust_tpl_backdrop(bust_renderer *const r, int w, int const h)
{
	/* the visible range (a view taller than 256 starts above 0) */
	int const top = bust_gfx_view_top(r), bottom = h + top > bust_gfx_view_bottom(r) ? h + top : bust_gfx_view_bottom(r);
	if (g_static_r != r) {
		memset(g_static, 0, sizeof g_static); static_make(r);
	}
	/* a new frame every second game frame: the menus' clock, not the passes (not the passes, which run faster with the
	 * mouse moving or the window unfocused) */
	u32 const tex = g_static[(g_static_clock / 2) % STATIC_FRAMES];
	if (!tex) {
		bust_gfx_draw_rect(r, 0, top, w, bottom - top, BUST_TPL_BACK); return;
	}
	for (int y = top - ((top % STATIC_H) + STATIC_H) % STATIC_H; y < bottom; y += STATIC_H) {
		for (int x = 0; x < w; x += STATIC_W) {
			bust_poly p;
			bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + STATIC_W), (f32)(y + STATIC_H));
			bust_poly_window(&p, tex, 0, 0, 0, STATIC_W, STATIC_H);
			bust_poly_flat(&p, 0x80, 0x80, 0x80, 0xffff);
			bust_gfx_submit(r, &p);
		}
	}
}

void bust_tpl_release(bust_renderer *const r)
{
	if (g_static_r != r) {
		return;
	}
	for (int k = 0; k < STATIC_FRAMES; k++) {
		if (g_static[k]) {
			bust_gfx_free_texture(r, g_static[k]);
		}
	}
	memset(g_static, 0, sizeof g_static);
	g_static_r = NULL;
}

void bust_tpl_pill(bust_renderer *const r, int const x, int const y, int w, int const h, u32 const rgb)
{
	/* a rect with half-disc ends: each row inset by the circle of radius h / 2 */
	f32 const rad = (f32)h / 2.0f;
	if (w < h) {
		w = h;
	}
	for (int j = 0; j < h; j++) {   /* polygons (the polygon pass: a bar's button), in the 2D layer's depth */
		f32 const dy = rad - ((f32)j + 0.5f);
		int const in = (int)lroundf(rad - sqrtf(rad * rad - dy * dy));
		bust_poly p;
		bust_poly_quad(&p, (f32)(x + in), (f32)(y + j), (f32)(x + w - in), (f32)(y + j + 1));
		bust_poly_flat(&p, (u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb, 0);
		bust_gfx_submit(r, &p);
	}
}

void bust_tpl_header(bust_renderer *const r, int const w, char const *const title) { bust_tpl_header_at(r, w, 0, title); }

void bust_tpl_header_at(bust_renderer *const r, int const w, int const dx, char const *const title)
{
	s16 const *const hd = bust_layv("template.header");
	if (dx >= w || dx <= -w) {
		return;
	}
	bust_tpl_rect(r, dx, hd[0], w, hd[1], BUST_TPL_PLATE);
	bust_tpl_rect(r, dx, hd[2], w, hd[3], BUST_TPL_GOLD);
	bust_tpl_text_centred(r, dx + w / 2, hd[4], title, 2, BUST_TPL_GOLD, w - 2 * hd[5]);
}

/* A colour of its own for a code: a hue from the code's letters, fairly bright. */
static u32 code_colour(char const *const code)
{
	u32 hsh = 2166136261u;
	for (char const *c = code ? code : ""; *c; c++) {
		hsh = (hsh ^ (u8)*c) * 16777619u;
	}
	f32 const hue = (f32)(hsh % 360u) / 60.0f, x = 1.0f - fabsf(fmodf(hue, 2.0f) - 1.0f);
	f32 rr = 0, gg = 0, bb = 0;
	switch ((int)hue) {
	case 0: rr = 1; gg = x; break;
	case 1: rr = x; gg = 1; break;
	case 2: gg = 1; bb = x; break;
	case 3: gg = x; bb = 1; break;
	case 4: rr = x; bb = 1; break;
	default: rr = 1; bb = x; break;
	}
	return (u32)(rr * 200 + 40) << 16 | (u32)(gg * 200 + 40) << 8 | (u32)(bb * 200 + 40);
}

static u32 mix(u32 const a, u32 const b, int const t, int const n)   /* a to b, step t of n */
{
	u32 o = 0;
	for (int sh = 0; sh <= 16; sh += 8) {
		int const ca = (int)(a >> sh & 0xff), cb = (int)(b >> sh & 0xff);
		o |= (u32)(ca + (cb - ca) * t / (n ? n : 1)) << sh;
	}
	return o;
}

void bust_tpl_card(bust_renderer *const r, int const x, int y, int const w, int h, char const *const code, u32 const stroke, bool const dim)
{
	/* the frame, a gradient from the code's colour at the top to the plate's at the bottom, and a silhouette: a head and the
	 * shoulders widening down to the card's foot */
	u32 col = code_colour(code);
	if (dim) {
		col = mix(col, BUST_TPL_PLATE, 3, 4);
	}
	bust_tpl_rect(r, x, y, w, h, stroke);
	int const bands = 16, ih = h - 4;
	for (int k = 0; k < bands; k++) {
		int const y0 = y + 2 + ih * k / bands, y1 = y + 2 + ih * (k + 1) / bands;
		bust_tpl_rect(r, x + 2, y0, w - 4, y1 - y0, mix(col, BUST_TPL_PLATE, k, bands - 1));
	}
	u32 const sil = mix(BUST_TPL_BACK, col, 1, 4);
	int const cx = x + w / 2, head_r = w / 8, hy = y + h / 4;
	for (int j = -head_r; j <= head_r; j++) {
		int const hw = (int)lroundf(sqrtf((f32)(head_r * head_r - j * j)));
		bust_tpl_rect(r, cx - hw, hy + j, 2 * hw + 1, 1, sil);
	}
	int const neck = head_r / 2, top = hy + head_r;
	bust_tpl_rect(r, cx - neck, top, 2 * neck + 1, head_r / 2, sil);
	for (int yy = top + head_r / 2, k = 0; yy < y + h - 2; yy++, k++) {
		int hw = head_r + k * 3 / 2 + (k < head_r ? k : head_r);
		if (hw > w / 2 - 6) {
			hw = w / 2 - 6;
		}
		bust_tpl_rect(r, cx - hw, yy, 2 * hw + 1, 1, sil);
	}
}
