/* font_text.c — see font_text.h. */
#include "font_text.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/font.h"

static char const *const FILES[BUST_TF_COUNT] = { "Chango-Regular.ttf", "RubikMonoOne-Regular.ttf", "PressStart2P-Regular.ttf",
	"DotGothic16-Regular.ttf" };

static char g_dir[1024];
static bust_font *g_face[BUST_TF_COUNT];
static bool g_tried[BUST_TF_COUNT];

enum { CACHE = 96 };   /* a Japanese list draws every row's label and value through here */
typedef struct {
	bust_renderer *r;
	u32 tex;
	int face, size, w, h;   /* w, h: the texture's pixels */
	f32 sx, sy;             /* the pixels a console unit took where it was drawn, across and down */
	int pad_x, pad_y;       /* the margin round the text in the texture */
	u32 rgb, outline, used;
	char text[320];   /* the whole text (a Japanese sentence's UTF-8 runs to about 300 bytes): a cut key never matches */
} entry;
static entry g_cache[CACHE];
static u32 g_clock;

bool bust_text_is_cjk(char const *s)
{
	for (u8 const *p = (u8 const *)s; p && *p; p++) {
		if (*p >= 0xe3 && *p <= 0xef) {
			return true;   /* a three-byte lead of U+3000..U+FFFF */
		}
	}
	return false;
}

void bust_font_text_set_dir(char const *const dir) { snprintf(g_dir, sizeof g_dir, "%s", dir ? dir : ""); }

static bust_font *face_of(bust_typeface f)
{
	if (f < 0 || f >= BUST_TF_COUNT) {
		return NULL;
	}
	if (!g_tried[f]) {
		g_tried[f] = true;
		char const *const env = getenv("BUST_FONTS");
		char const *const dir = env && *env ? env : g_dir;
		char path[1200], err[200] = "";
		snprintf(path, sizeof path, "%s/%s", dir[0] ? dir : ".", FILES[f]);
		g_face[f] = bust_font_load(path, err, sizeof err);
		if (!g_face[f]) {
			bust_warnf("font: %s: %s (the built-in font draws instead)\n", path, err[0] ? err : "not loaded");
		}
	}
	return g_face[f];
}

bool bust_font_text_available(bust_typeface const face) { return face_of(face) != NULL; }
bust_font const *bust_font_text_face(bust_typeface const face) { return face_of(face); }

static u32 next_cp(unsigned char const **s)
{
	unsigned char const *p = *s;
	u32 c = *p++;
	int const extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
	if (extra) {
		c &= 0x3f >> extra;
	}
	for (int i = 0; i < extra; i++) {
		if ((*p & 0xc0) != 0x80) {
			break;
		}
		c = c << 6 | (*p++ & 0x3f);
	}
	*s = p;
	return c;
}

/* The pen's advance over the text at px pixels to the em (kerning included). */
static f32 measure(bust_font const *f, char const *const text, f32 const px, f32 *const ascent, f32 *const descent)
{
	bust_font_metrics const m = bust_font_get_metrics(f);
	f32 const k = px / (f32)m.units_per_em;
	if (ascent) {
		*ascent = (f32)m.ascender * k;
	}
	if (descent) {
		*descent = (f32)-m.descender * k;
	}
	f32 pen = 0;
	int prev = -1;
	for (unsigned char const *s = (unsigned char const *)text; *s;) {
		int g = bust_font_glyph(f, next_cp(&s));
		if (prev >= 0) {
			pen += (f32)bust_font_kerning(f, prev, g) * k;
		}
		pen += (f32)bust_font_advance(f, g) * k;
		prev = g;
	}
	return pen;
}

static entry const *get(bust_renderer *const r, bust_typeface const face, char const *const text, int const size, u32 const rgb, u32 const outline)
{
	bust_font const *f = face_of(face);
	if (!f || !text || !*text || size <= 0 || strlen(text) >= sizeof g_cache[0].text) {
		return NULL;
	}
	/* the pixels of where it will be drawn (the flat layer's at the output's resolution, gfx.h): a unit is narrower than
	 * it is tall on every picture, so the two differ */
	f32 sx, sy;
	bust_gfx_unit_pixels(r, &sx, &sy);
	entry *free_e = &g_cache[0];
	for (int i = 0; i < CACHE; i++) {
		entry *const e = &g_cache[i];
		if (e->tex && e->r == r && e->face == (int)face && e->size == size && e->rgb == rgb && e->outline == outline && e->sx == sx
			&& e->sy == sy && !strcmp(e->text, text)) {
			e->used = ++g_clock; return e;
		}
		if (!e->tex || (free_e->tex && e->used < free_e->used)) {
			free_e = e;
		}
	}
	/* draw it: the glyphs' coverage at size x sy pixels to the em, its columns then averaged down (or spread) to the
	 * unit's width in pixels, cut at half; the outline round it, a unit wide */
	f32 const px = (f32)size * sy;
	int const olx = outline >> 24 ? 0 : (int)ceilf(sx), oly = outline >> 24 ? 0 : (int)ceilf(sy);
	f32 asc, desc;
	f32 const adv = measure(f, text, px, &asc, &desc);
	int const pad_y = oly + 2, pad_x = olx + 1;
	int const W0 = (int)ceilf(adv) + 2, H = (int)ceilf(asc + desc) + 2 * pad_y;
	int const W = (int)ceilf((f32)W0 * sx / sy) + 2 * pad_x;
	if (W0 <= 0 || W <= 0 || H <= 0 || W > 4096 || W0 > 8192 || H > 1024) {
		return NULL;
	}
	u8 *const cov0 = bust_calloc((size_t)W0 * H, 1);
	u8 *const cov = bust_calloc((size_t)W * H, 1);
	if (!cov0 || !cov) {
		bust_free(cov0); bust_free(cov); return NULL;
	}
	bust_font_metrics const m = bust_font_get_metrics(f);
	f32 const k = px / (f32)m.units_per_em;
	f32 pen = 1.0f;
	int prev = -1;
	int const base = pad_y + (int)ceilf(asc);
	for (unsigned char const *s = (unsigned char const *)text; *s;) {
		int g = bust_font_glyph(f, next_cp(&s));
		if (prev >= 0) {
			pen += (f32)bust_font_kerning(f, prev, g) * k;
		}
		bust_font_bitmap b;
		int const ix = (int)floorf(pen);
		if (bust_font_render(f, g, px, pen - (f32)ix, &b)) {
			for (int y = 0; y < b.h; y++) {
				for (int x = 0; x < b.w; x++) {
					int const X = ix + b.left + x, Y = base + b.top + y;
					if (X < 0 || Y < 0 || X >= W0 || Y >= H) {
						continue;
					}
					u8 c = b.pixels[(size_t)y * b.w + x];
					if (c > cov0[(size_t)Y * W0 + X]) {
						cov0[(size_t)Y * W0 + X] = c;
					}
				}
			}
			bust_font_bitmap_free(&b);
		}
		pen += (f32)bust_font_advance(f, g) * k;
		prev = g;
	}
	/* the columns: each of the texture's is the mean of the drawn ones under it */
	f32 const step = sy / sx;
	for (int x = 0; x < W - 2 * pad_x; x++) {
		f32 const a0 = (f32)x * step, a1 = (f32)(x + 1) * step;
		for (int y = 0; y < H; y++) {
			f32 sum = 0.0f;
			for (int c = (int)floorf(a0); c < (int)ceilf(a1) && c < W0; c++) {
				f32 const lo = (f32)c > a0 ? (f32)c : a0, hi = (f32)(c + 1) < a1 ? (f32)(c + 1) : a1;
				if (hi > lo) {
					sum += (f32)cov0[(size_t)y * W0 + c] * (hi - lo);
				}
			}
			cov[(size_t)y * W + pad_x + x] = (u8)(sum / step + 0.5f);
		}
	}
	bust_free(cov0);
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = (u32)W; t.h = (u32)H; t.direct = true;
	t.rgba = bust_calloc((size_t)W * H, 4);
	if (!t.rgba) {
		bust_free(cov); return NULL;
	}
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			u8 *const o = t.rgba + ((size_t)y * W + x) * 4;
			if (cov[(size_t)y * W + x] >= 128) {
				o[0] = (u8)(rgb >> 16); o[1] = (u8)(rgb >> 8); o[2] = (u8)rgb; o[3] = 255; continue;
			}
			bool near = false;   /* the outline: within a unit (an ellipse of olx by oly pixels) of an inked pixel */
			for (int dy = -oly; dy <= oly; dy++) {
				if (near) {
					break;
				}
				for (int dx = -olx; dx <= olx; dx++) {
					if (near) {
						break;
					}
					int const X = x + dx, Y = y + dy;
					near = dx * dx * (oly * oly + oly) + dy * dy * (olx * olx + olx) <= (olx * olx + olx) * (oly * oly + oly)
						&& X >= 0 && Y >= 0 && X < W && Y < H && cov[(size_t)Y * W + X] >= 128;
				}
			}
			if (near) {
				o[0] = (u8)(outline >> 16); o[1] = (u8)(outline >> 8); o[2] = (u8)outline; o[3] = 255;
			}
		}
	}
	bust_free(cov);
	if (free_e->tex && free_e->r == r) {
		bust_gfx_free_texture(r, free_e->tex);
	}
	memset(free_e, 0, sizeof *free_e);
	free_e->tex = bust_gfx_upload_texture(r, &t);
	bust_texture_free(&t);
	if (!free_e->tex) {
		return NULL;
	}
	free_e->r = r; free_e->face = (int)face; free_e->size = size; free_e->rgb = rgb; free_e->outline = outline; free_e->sx = sx; free_e->sy = sy;
	free_e->pad_x = pad_x; free_e->pad_y = pad_y;
	free_e->w = W; free_e->h = H; free_e->used = ++g_clock;
	snprintf(free_e->text, sizeof free_e->text, "%s", text);
	return free_e;
}

int bust_font_text_width(bust_renderer const *const r, bust_typeface const face, char const *const text, int const size)
{
	bust_font const *const f = face_of(face);
	if (!f || !text) {
		return 0;
	}
	(void)r;
	return (int)ceilf(measure(f, text, (f32)size, NULL, NULL));
}

bool bust_font_text_draw(bust_renderer *const r, bust_typeface const face, char const *const text, int const x, int const y, int const size, u32 const rgb, u32 const outline)
{
	entry const *const e = get(r, face, text, size, rgb, outline);
	if (!e) {
		return false;
	}
	/* the pen starts a drawn pixel into the text's own columns */
	f32 const x0 = (f32)x - ((f32)e->pad_x + e->sx / e->sy) / e->sx, y0 = (f32)y - (f32)e->pad_y / e->sy;
	bust_poly p;
	bust_poly_quad(&p, x0, y0, x0 + (f32)e->w / e->sx, y0 + (f32)e->h / e->sy);
	bust_poly_window(&p, e->tex, 0, 0, 0, (f32)e->w, (f32)e->h);
	bust_poly_flat(&p, 0x80, 0x80, 0x80, 0);
	bust_gfx_submit(r, &p);
	return true;
}

bool bust_font_text_draw_centred(bust_renderer *const r, bust_typeface const face, char const *const text, int const cx, int const y, int const size, u32 const rgb, u32 const outline)
{
	if (!face_of(face)) {
		return false;
	}
	return bust_font_text_draw(r, face, text, cx - bust_font_text_width(r, face, text, size) / 2, y, size, rgb, outline);
}

void bust_font_text_release(bust_renderer *const r)
{
	for (int i = 0; i < CACHE; i++) {
		if (g_cache[i].tex && g_cache[i].r == r) {
			bust_gfx_free_texture(r, g_cache[i].tex); memset(&g_cache[i], 0, sizeof g_cache[i]);
		}
	}
}
