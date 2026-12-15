/* ascifont.c — see ascifont.h. */
#include "ascifont.h"

#include <string.h>

#include "../script/page.h"
#include "font_text.h"
#include "ui_font.h"
#include "view_tables.h"


bool bust_ascifont_load(bust_ascifont *const f, bust_assets *const a, bust_renderer *const r)
{
	memset(f, 0, sizeof *f);
	u32 e;
	bust_archive *const ar = bust_art_archive(a, "ascii_font", 0, &e);
	bust_texture t;
	if (!ar || !bust_archive_texture(ar, e, &t)) {
		return false;
	}
	f->tex = bust_gfx_upload_texture(r, &t);
	bust_gfx_lettering(r, f->tex);
	return f->tex != 0;
}

void bust_ascifont_free(bust_ascifont *const f, bust_renderer *const r)
{
	if (f->tex) {
		bust_gfx_free_texture(r, f->tex);
	}
	f->tex = 0;
}

static bool overlay_char(int const c) { return c == '^' || c == '~' || c == '`' || c == '}' || c == '{' || c == '|'; }

/* Without the disc's menu font (a content-less build: no glyph table) the open fonts stand in (font_text.h), so the lists,
 * the bar and the help draw as they do with the disc (pills, bar, icons and mouse targets included). The cells keep the disc font's heights; the face is Rubik Mono One. */
static int const fb_cell[4] = { 8, 11, 9, 9 }, fb_size[4] = { 7, 8, 11, 11 };
static bool fallback(void) { return bust_font_cell[2] == 0 && bust_font_text_available(BUST_TF_SMALL); }
bool bust_ascifont_ready(bust_ascifont const *const f) { return (f && f->tex) || fallback(); }

/* the text without the accent codes (the open fonts draw the plain letters) */
static void plain(char const *s, char *const out, size_t const n)
{
	size_t k = 0;
	while (*s && k + 1 < n) {
		if (!overlay_char((u8)*s)) {
			out[k++] = *s;
		}
		s++;
	}
	out[k] = 0;
}

/* The glyph of a character, or NULL when it has none (blank, unprintable, or u = 0xff). */
static u8 const *glyph(int const c, int const font)
{
	if (c < 0x21 || c > 0x7f) {
		return NULL;
	}
	int i = c - 0x20;
	if (i >= BUST_FONT_GLYPHS) {
		return NULL;
	}
	u8 const *const g = bust_font_glyph[font & 3][i];
	return g[0] == 0xff ? NULL : g;
}

bool bust_ascifont_has(int const c, int const font) { return fallback() ? c > 0x20 && c < 0x7f && c != '&' : glyph(c, font) != NULL; }

/* Japanese text (the port's, LANGUAGES.md "Japanese"): DotGothic16 at the cell's height, the palettes' looks */
static u32 const pal_rgb[8] = { 0xffffff, 0xa8b0c8, 0xffd040, 0xffd040, 0x606878, 0xffffff, 0xffd040, 0xa8b0c8 };
static int ja_size(int const font) { return (fallback() ? fb_cell[font & 3] : bust_font_cell[font & 3]) + 2; }

int bust_ascifont_width(char const *s, int const font)
{
	if (bust_text_is_cjk(s)) {
		return bust_font_text_width(NULL, BUST_TF_JAPANESE, s, ja_size(font));
	}
	if (fallback()) {
		char t[256]; plain(s, t, sizeof t); return bust_font_text_width(NULL, BUST_TF_SMALL, t, fb_size[font & 3]);
	}
	int pen = 0;
	for (; *s; s++) {
		u8 const *const g = glyph((u8)*s, font);
		if (!g && overlay_char((u8)*s)) {
			continue;   /* a mark the font lacks: drawn from font 2's, no advance */
		}
		if (!g) {
			pen += 9;
		} else if (!overlay_char((u8)*s)) {
			pen += 1 + g[2];
		}
	}
	return pen;
}

int bust_ascifont_cell(int const font) { return fallback() ? fb_cell[font & 3] : bust_font_cell[font & 3]; }

void bust_ascifont_draw(bust_ascifont const *const f, bust_renderer *const r, int const ox, int const oy, int const x, int const y, char const *const s, int font, int const pal)
{
	bust_ascifont_draw_sx(f, r, ox, oy, x, y, s, font, pal, 1.0f);
}

u16 bust_ascifont_depth = 0;
u8 bust_ascifont_shade = 0x80;

void bust_ascifont_draw_sx(bust_ascifont const *const f, bust_renderer *const r, int const ox, int const oy, int const x, int const y, char const *const s, int font, int const pal, f32 const sx)
{
	if (bust_text_is_cjk(s)) {
		bust_text_log_edge(s, ox + x, ox + x + bust_ascifont_width(s, font), bust_gfx_width(r));
		bust_font_text_draw(r, BUST_TF_JAPANESE, s, ox + x, oy + y - 1, ja_size(font), pal_rgb[pal & 7], 0x000000);
		return;
	}
	if (!f->tex && fallback()) {   /* the open font: the palettes' looks, an outline for the noise under it */
		u32 const *const rgb = pal_rgb;
		char t[256];
		plain(s, t, sizeof t);
		bust_font_text_draw(r, BUST_TF_SMALL, t, ox + x, oy + y + 1, fb_size[font & 3], rgb[pal & 7], 0x000000);
		return;
	}
	if (!f->tex) {
		return;
	}
	font &= 3;
	bust_text_log_edge(s, ox + x, ox + x + (int)((f32)bust_ascifont_width(s, font) * sx), bust_gfx_width(r));
	int pen = 0, prev_w = 0;
	int const cell = bust_font_cell[font];
	s16 const *const face = bust_font_face[font];
	for (int i = 0; i < 60 && s[i]; i++) {
		int const c = (u8)s[i];
		u8 const *const g = glyph(c, font);
		if (!g && overlay_char(c) && font != 2 && glyph(c, 2)) {
			/* a mark this font has no glyph for (font 1 has no tilde or cedilla): font 2's at half its size, centred on the
			 * letter before, above it (the tilde) or under it (the cedilla) */
			u8 const *const g2 = glyph(c, 2);
			s16 const *const f2 = bust_font_face[2];
			int const c2 = bust_font_cell[2], mw = g2[2] / 2, mh = (c2 + 1) / 2;
			int const mx = x + pen - 1 - prev_w + (prev_w - mw) / 2, my = c == '|' ? y + cell - 1 : y - mh + 1;
			bust_poly p;
			f32 const x0 = (f32)x + (f32)(mx - x) * sx;
			bust_poly_quad(&p, (f32)ox + x0, (f32)(oy + my), (f32)ox + x0 + (f32)mw * sx, (f32)(oy + my + mh));
			bust_poly_window(&p, f->tex, (u32)(f2[2] + pal), (f32)(f2[0] + g2[0]), (f32)(f2[1] + g2[1]), (f32)(f2[0] + g2[0] + g2[2]),
				(f32)(f2[1] + g2[1] + c2));
			bust_poly_flat(&p, bust_ascifont_shade, bust_ascifont_shade, bust_ascifont_shade, bust_ascifont_depth);
			bust_gfx_submit(r, &p);
			continue;
		}
		if (!g) {
			pen += 9; continue;
		}
		int w = g[2], gx, gy = y;
		if (overlay_char(c)) {
			int const e = prev_w - w;   /* the original: (t2 - s1) + (sign bit), arithmetic shift right 1 */
			gx = x + pen - 1 - prev_w + ((e + (e < 0)) >> 1);
			gy = c == '|' ? y + cell - 1 : y - cell;
		} else {
			gx = x + pen;
			pen += 1 + w;
		}
		bust_poly p;
		f32 const x0 = (f32)x + (f32)(gx - x) * sx;
		bust_poly_quad(&p, (f32)ox + x0, (f32)(oy + gy), (f32)ox + x0 + (f32)w * sx, (f32)(oy + gy + cell));
		bust_poly_window(&p, f->tex, (u32)(face[2] + pal), (f32)(face[0] + g[0]), (f32)(face[1] + g[1]), (f32)(face[0] + g[0] + w),
			(f32)(face[1] + g[1] + cell));
		bust_poly_flat(&p, bust_ascifont_shade, bust_ascifont_shade, bust_ascifont_shade, bust_ascifont_depth);
		bust_gfx_submit(r, &p);
		prev_w = w;
	}
}
