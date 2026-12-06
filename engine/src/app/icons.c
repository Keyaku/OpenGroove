/* icons.c — the application icons (icons.h). */
#include "icons.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../game/exe.h"
#include "../game/region.h"
#include "../pack/png.h"
#include "../script/page.h"
#include "paths.h"

/* The memory card header (.claude/docs/formats/SaveIcon.md): "SC", the icon flag (0x11: one frame), the block count, the title;
 * the 16-entry palette at + 0x60, frame 0's 16 x 16 4bpp pixels at + 0x80. */
/* The memory card save's header in the executable: PAL vaddr 0x80055044 (file offset 0x45844), translated to the edition's
 * (NTSC-U 0x80054ef0: a 0x200-byte header with three frames, .claude/docs/decomp/ntsc.md "Front end and save"). */
#define SAVE_HEADER_VADDR 0x80055044u

/* The logo on black: the art set's icon_logo picture through icon_logo_cut's palette row and rectangle (scripts/assets/art/
 * intl.bdat). */

static void rgb555(u16 const c, u8 *const p)
{
	p[0] = (u8)((c & 31) << 3 | (c & 31) >> 2);
	p[1] = (u8)(((c >> 5) & 31) << 3 | ((c >> 5) & 31) >> 2);
	p[2] = (u8)(((c >> 10) & 31) << 3 | ((c >> 10) & 31) >> 2);
	p[3] = 255;
}

/* The header's file offset and its frame count (the icon flag's low nibble: 0x11 one frame, 0x12 two, 0x13 three), or 0. */
static int save_header(bust_assets *a, u8 const **exe, u32 *const o)
{
	size_t n = 0;
	*exe = a ? bust_exe_file(a, &n) : NULL;
	*o = bust_ra(SAVE_HEADER_VADDR) - BUST_EXE_LOAD_ADDR + BUST_EXE_HEADER;
	u8 const *const e = *exe;
	if (!e || n < *o + 0x80 || e[*o] != 'S' || e[*o + 1] != 'C' || (e[*o + 2] & 0xf0) != 0x10) {
		return 0;
	}
	int const frames = e[*o + 2] & 0x0f;
	if (frames < 1 || frames > 3 || n < *o + 0x80 + 0x80u * (u32)frames) {
		return 0;
	}
	return frames;
}

int bust_icon_save_frames(bust_assets *const a)
{
	u8 const *exe;
	u32 o;
	return save_header(a, &exe, &o);
}

bool bust_icon_save_image(bust_assets *const a, bust_icon_image *const out) { return bust_icon_save_frame(a, 0, out); }

bool bust_icon_save_frame(bust_assets *const a, int const frame, bust_icon_image *const out)
{
	memset(out, 0, sizeof *out);
	u8 const *exe;
	u32 o;
	int const frames = save_header(a, &exe, &o);
	if (frame < 0 || frame >= frames) {
		return false;
	}
	u32 const pix = o + 0x80 + 0x80u * (u32)frame;
	out->w = out->h = 16;
	out->rgba = bust_calloc(16 * 16, 4);
	if (!out->rgba) {
		return false;
	}
	for (int i = 0; i < 256; i++) {
		int const v = (exe[pix + i / 2] >> ((i & 1) * 4)) & 15;
		u16 const c = rd16(exe + o + 0x60 + 2 * v);
		if (v == 0 && c == 0) {
			continue;   /* entry 0, black with the STP bit clear: transparent */
		}
		rgb555(c, out->rgba + 4 * i);
	}
	return true;
}

/* An indexed texture's rectangle in palette row `row`, as RGBA. */
static bool tex_rect(bust_texture const *const t, int const row, int const rc[4], bust_icon_image *const out)
{
	if (!t->index || !t->clut || row >= (int)t->clut_count) {
		return false;
	}
	out->w = rc[2];
	out->h = rc[3];
	out->rgba = bust_calloc((size_t)out->w * out->h, 4);
	if (!out->rgba) {
		return false;
	}
	for (int y = 0; y < out->h; y++) {
		for (int x = 0; x < out->w; x++) {
			int sx = rc[0] + x, sy = rc[1] + y;
			u8 *const d = out->rgba + 4 * ((size_t)y * out->w + x);
			if (sx >= (int)t->w || sy >= (int)t->h) {
				d[3] = 255; continue;
			}
			rgb555(t->clut[(size_t)row * 256 + t->index[(size_t)sy * t->w + sx]], d);
		}
	}
	return true;
}

bool bust_icon_logo_image(bust_assets *const a, bust_icon_image *const out)
{
	memset(out, 0, sizeof *out);
	u32 e;
	int cut[5];
	bust_archive *const ar = bust_art_archive(a, "icon_logo", 0, &e);
	bust_texture t;
	if (bust_art_ints("icon_logo_cut", cut, 5) != 5 || !ar || !bust_archive_texture(ar, e, &t)) {
		return false;
	}
	bool ok = tex_rect(&t, cut[0], cut + 1, out);
	bust_texture_free(&t);
	return ok;
}

bool bust_icon_title_image(bust_assets *const a, bust_icon_image *const out)
{
	memset(out, 0, sizeof *out);
	u32 e0, e1;
	bust_archive *const ar = bust_art_archive(a, "title", 0, &e0);
	bust_texture half[2];
	memset(half, 0, sizeof half);
	bool ok = ar && bust_art_entry("title", 1, NULL, 0, &e1) && bust_archive_texture(ar, e0, &half[0]) && bust_archive_texture(ar, e1, &half[1]);
	bust_icon_image h[2];
	memset(h, 0, sizeof h);
	static int const rc[4] = { 0, 0, 256, 256 };
	ok = ok && tex_rect(&half[0], 0, rc, &h[0]) && tex_rect(&half[1], 0, rc, &h[1]);
	if (ok) {
		out->w = 512;
		out->h = 256;
		out->rgba = bust_calloc(512 * 256, 4);
		ok = out->rgba != NULL;
		for (int y = 0; ok && y < 256; y++) {
			for (int k = 0; k < 2; k++) {
				memcpy(out->rgba + 4 * ((size_t)y * 512 + 256 * k), h[k].rgba + 4 * (size_t)y * 256, 256 * 4);
			}
		}
	}
	bust_icon_free(&h[0]);
	bust_icon_free(&h[1]);
	bust_texture_free(&half[0]);
	bust_texture_free(&half[1]);
	return ok;
}

/* The engine's own icon, as packaging/linux/io.github.Keyaku.OpenGroove.svg has it (128 units a side): a record on a violet
 * plate, the play triangle on its label. */
typedef enum {
	APP_ICON_PLATE,    /* the rounded plate, clear round it */
	APP_ICON_SQUARE,   /* the plate over the whole square (the system rounds it) */
	APP_ICON_DISC      /* the record alone on clear, for Android's adaptive icon (108 dp, the middle 72 the 128 units; the
	                    * background is res/drawable/ic_launcher_background.xml) */
} app_icon_shape;

/* `c` over with `o` at opacity `k`. */
static void mix(f32 c[3], f32 const o[3], f32 k)
{
	for (int i = 0; i < 3; i++) {
		c[i] += (o[i] - c[i]) * k;
	}
}

/* The colour at (x, y) of the 128 units; false where it is clear. */
static bool app_icon_at(app_icon_shape const shape, f32 x, f32 y, f32 c[3])
{
	static f32 const plate0[3] = { 0x3a, 0x14, 0x66 }, dark[3] = { 0x0f, 0x05, 0x24 };
	static f32 const disc0[3] = { 0xff, 0x9a, 0x1f }, disc1[3] = { 0xff, 0x3d, 0x7f }, play[3] = { 0xff, 0xd3, 0x4d };
	f32 const dx = x - 64.0f, dy = y - 64.0f, d = sqrtf(dx * dx + dy * dy);
	if (d >= 44.0f) {
		if (shape == APP_ICON_DISC) {
			return false;
		}
		if (shape == APP_ICON_PLATE) {   /* 4..124, its corners of radius 26 */
			f32 const ex = fabsf(dx) - 34.0f, ey = fabsf(dy) - 34.0f;
			f32 const qx = ex > 0 ? ex : 0, qy = ey > 0 ? ey : 0;
			if (qx * qx + qy * qy > 26.0f * 26.0f) {
				return false;
			}
		}
		f32 const t = (x + y - 8.0f) / 240.0f;
		memcpy(c, plate0, sizeof plate0);
		mix(c, dark, t < 0 ? 0 : t > 1 ? 1 : t);
		return true;
	}
	memcpy(c, disc0, sizeof disc0);
	mix(c, disc1, d / 44.0f);
	if (fabsf(d - 34.0f) < 1.0f || fabsf(d - 25.0f) < 1.0f) {
		mix(c, dark, 0.35f);   /* the grooves */
	}
	if (d < 14.0f) {
		memcpy(c, dark, sizeof dark);
	}
	if (x >= 58.0f && fabsf(dy) <= (72.0f - x) * 8.0f / 14.0f) {
		memcpy(c, play, sizeof play);
	}
	return true;
}

/* The icon centred in w x h, 4 x 4 samples a pixel. */
static bool app_icon(app_icon_shape const shape, int w, int h, bust_icon_image *const out)
{
	memset(out, 0, sizeof *out);
	out->rgba = bust_calloc((size_t)w * h, 4);
	if (!out->rgba) {
		return false;
	}
	out->w = w; out->h = h;
	f32 const side = (f32)(w < h ? w : h), unit = 128.0f / side * (shape == APP_ICON_DISC ? 108.0f / 72.0f : 1.0f);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			f32 acc[3] = { 0, 0, 0 };
			int n = 0;
			for (int k = 0; k < 16; k++) {
				f32 const sx = (f32)x + ((f32)(k & 3) + 0.5f) / 4.0f - (f32)w / 2.0f, sy = (f32)y + ((f32)(k >> 2) + 0.5f) / 4.0f - (f32)h / 2.0f;
				f32 c[3];
				if (app_icon_at(shape, 64.0f + sx * unit, 64.0f + sy * unit, c)) {
					acc[0] += c[0]; acc[1] += c[1]; acc[2] += c[2];
					n++;
				}
			}
			u8 *const p = out->rgba + 4 * ((size_t)y * w + x);
			for (int i = 0; i < 3 && n; i++) {
				p[i] = (u8)(acc[i] / (f32)n + 0.5f);
			}
			p[3] = (u8)(n * 255 / 16);
		}
	}
	return true;
}

bool bust_icon_window(bust_assets *const a, int const size, bust_icon_image *const out)
{
	bust_icon_image save;
	memset(&save, 0, sizeof save);
	if (a && bust_icon_save_image(a, &save)) {
		bool const ok = bust_icon_render(&save, size, 1.0f, true, true, out);
		bust_icon_free(&save);
		return ok;
	}
	return app_icon(APP_ICON_PLATE, size, size, out);
}

bool bust_icon_render(bust_icon_image const *const src, int const size, f32 const fill, bool const pixel_art, bool const clear, bust_icon_image *const out)
{
	return bust_icon_render_wh(src, size, size, fill, pixel_art, clear, out);
}

bool bust_icon_render_wh(bust_icon_image const *const src, int const ow, int const oh, f32 const fill, bool const pixel_art, bool const clear, bust_icon_image *const out)
{
	memset(out, 0, sizeof *out);
	if (!src || !src->rgba) {
		return app_icon(clear ? APP_ICON_PLATE : APP_ICON_SQUARE, ow, oh, out);
	}
	out->w = ow;
	out->h = oh;
	out->rgba = bust_calloc((size_t)ow * oh, 4);
	if (!out->rgba) {
		return false;
	}
	if (!clear) {
		for (int i = 0; i < ow * oh; i++) {
			out->rgba[4 * i + 3] = 255;
		}
	}
	/* the fitted size: the whole source inside fill of the output, its aspect kept (whole multiples for pixel art when
	 * they fit) */
	f32 sw = fill * (f32)ow / (f32)src->w, sh = fill * (f32)oh / (f32)src->h, s = sw < sh ? sw : sh;
	if (pixel_art && s >= 1.0f) {
		s = (f32)(int)s;
	}
	int dw = (int)((f32)src->w * s + 0.5f), dh = (int)((f32)src->h * s + 0.5f);
	if (dw < 1) {
		dw = 1;
	}
	if (dh < 1) {
		dh = 1;
	}
	int const ox = (ow - dw) / 2, oy = (oh - dh) / 2;
	for (int y = 0; y < dh; y++) {
		for (int x = 0; x < dw; x++) {
			u8 *const d = out->rgba + 4 * ((size_t)(oy + y) * ow + ox + x);
			if (s > 1.0f && !pixel_art) {   /* bilinear up: the source sampled at this pixel's centre */
				f32 fx = ((f32)x + 0.5f) / s - 0.5f, fy = ((f32)y + 0.5f) / s - 0.5f;
				if (fx < 0) {
					fx = 0;
				}
				if (fy < 0) {
					fy = 0;
				}
				int const ix = (int)fx, iy = (int)fy, jx = ix + 1 < src->w ? ix + 1 : ix, jy = iy + 1 < src->h ? iy + 1 : iy;
				f32 ax = fx - (f32)ix, ay = fy - (f32)iy, c[4];
				for (int k = 0; k < 4; k++) {
					u8 const *const p00 = src->rgba + 4 * ((size_t)iy * src->w + ix), *const p10 = src->rgba + 4 * ((size_t)iy * src->w + jx);
					u8 const *const p01 = src->rgba + 4 * ((size_t)jy * src->w + ix), *const p11 = src->rgba + 4 * ((size_t)jy * src->w + jx);
					c[k] = (1 - ay) * ((1 - ax) * p00[k] + ax * p10[k]) + ay * ((1 - ax) * p01[k] + ax * p11[k]);
				}
				for (int k = 0; k < 3; k++) {
					d[k] = (u8)(clear ? c[k] : c[k] * c[3] / 255.0f);
				}
				d[3] = clear ? (u8)c[3] : 255;
				continue;
			}
			/* the source pixels under this one (a box filter down; nearest up) */
			int x0 = (int)((f32)x / s), x1 = (int)((f32)(x + 1) / s), y0 = (int)((f32)y / s), y1 = (int)((f32)(y + 1) / s);
			if (x1 <= x0) {
				x1 = x0 + 1;
			}
			if (y1 <= y0) {
				y1 = y0 + 1;
			}
			if (x1 > src->w) {
				x1 = src->w;
			}
			if (y1 > src->h) {
				y1 = src->h;
			}
			u32 acc[4] = { 0, 0, 0, 0 }, cnt = 0;
			for (int sy = y0; sy < y1; sy++) {
				for (int sx = x0; sx < x1; sx++) {
					u8 const *const p = src->rgba + 4 * ((size_t)sy * src->w + sx);
					for (int k = 0; k < 3; k++) {
						acc[k] += (u32)p[k] * p[3];
					}
					acc[3] += p[3];
					cnt++;
				}
			}
			if (!cnt) {
				continue;
			}
			u32 const alpha = acc[3] / cnt;
			for (int k = 0; k < 3; k++) {
				u32 const c = acc[3] ? acc[k] / acc[3] : 0;   /* the covered pixels' colour */
				d[k] = clear ? (u8)c : (u8)(c * alpha / 255);   /* over black */
			}
			d[3] = clear ? (u8)alpha : 255;
		}
	}
	return true;
}

void bust_icon_free(bust_icon_image *im)
{
	if (im) {
		bust_free(im->rgba); memset(im, 0, sizeof *im);
	}
}

static bool write_png(char const *const dir, char const *const name, bust_icon_image const *im)
{
	if (!bust_make_dirs(dir)) {
		return false;
	}
	char path[1024];
	snprintf(path, sizeof path, "%s/%s", dir, name);
	size_t len = 0;
	u8 *png = bust_png_encode(im->rgba, (u32)im->w, (u32)im->h, 4, &len);
	bool const ok = png && bust_write_file(path, png, len, false);
	bust_free(png);
	if (ok) {
		printf("  %s (%d x %d)\n", path, im->w, im->h);
	}
	return ok;
}

static int emit_wh(char const *out, char const *sub, char const *name, bust_icon_image const *src, int w, int h, f32 fill,
	bool pixel_art, bool clear);

static int emit(char const *const out, char const *const sub, char const *const name, bust_icon_image const *const src, int const size, f32 const fill, bool const pixel_art,
	bool const clear)
{
	return emit_wh(out, sub, name, src, size, size, fill, pixel_art, clear);
}

static int emit_wh(char const *const out, char const *const sub, char const *const name, bust_icon_image const *const src, int const w, int const h, f32 const fill,
	bool const pixel_art, bool const clear)
{
	char dir[900];
	snprintf(dir, sizeof dir, "%s/%s", out, sub);
	bust_icon_image im;
	if (!bust_icon_render_wh(src, w, h, fill, pixel_art, clear, &im)) {
		return -1;
	}
	bool const ok = write_png(dir, name, &im);
	bust_icon_free(&im);
	return ok ? 1 : -1;
}

/* The record alone (APP_ICON_DISC). */
static int emit_disc(char const *const out, char const *const sub, char const *const name, int const size)
{
	char dir[900];
	snprintf(dir, sizeof dir, "%s/%s", out, sub);
	bust_icon_image im;
	if (!app_icon(APP_ICON_DISC, size, size, &im)) {
		return -1;
	}
	bool const ok = write_png(dir, name, &im);
	bust_icon_free(&im);
	return ok ? 1 : -1;
}

int bust_icons_write(bust_assets *const a, char const *const out)
{
	bust_icon_image save, logo;
	bool const have_save = bust_icon_save_image(a, &save), have_logo = bust_icon_logo_image(a, &logo);
	printf("icons: %s, %s\n", have_logo ? "HIRO's stage logo" : "no logo art: the engine's icon", have_save ? "the save's icon" : "no save icon: the engine's");
	bust_icon_image const *const lg = have_logo ? &logo : NULL, *const sv = have_save ? &save : NULL;
	int n = 0, r = 0;
	/* Steam: the small icon (the client's 16 / 32 / 64) the save's, the client icon and the community icon the logo */
	static int const small[3] = { 16, 32, 64 };
	char name[64];
	for (int i = 0; i < 3; i++) {
		if (r < 0) {
			break;
		}
		snprintf(name, sizeof name, "icon_small_%d.png", small[i]);
		r = emit(out, "steam", name, sv, small[i], 1.0f, true, true);
		n += r > 0;
	}
	static int const big[3] = { 32, 184, 256 };
	for (int i = 0; i < 3; i++) {
		if (r < 0) {
			break;
		}
		snprintf(name, sizeof name, "icon_%d.png", big[i]);
		r = emit(out, "steam", name, lg, big[i], 0.92f, false, !lg);
		n += r > 0;
	}
	/* Android: the launcher icon by density (48 dp; the logo inside the round mask's 2/3) */
	static struct { char const *dir; int px; } const dens[5] = {
		{ "mipmap-mdpi", 48 }, { "mipmap-hdpi", 72 }, { "mipmap-xhdpi", 96 }, { "mipmap-xxhdpi", 144 }, { "mipmap-xxxhdpi", 192 } };
	for (int i = 0; i < 5; i++) {
		if (r < 0) {
			break;
		}
		snprintf(name, sizeof name, "android/res/%s", dens[i].dir);
		r = emit(out, name, "ic_launcher.png", lg, dens[i].px, 0.66f, false, !lg);
		n += r > 0;
	}
	/* the adaptive icon's foreground (Android 8+: mipmap-anydpi-v26/ic_launcher.xml over the plate's colours, which the logo's
	 * black covers): 108 dp, the
	 * launcher's mask shows the middle 72 dp, the logo inside the 66 dp safe circle */
	for (int i = 0; i < 5; i++) {
		if (r < 0) {
			break;
		}
		snprintf(name, sizeof name, "android/res/%s", dens[i].dir);
		int const px = dens[i].px * 108 / 48;
		r = lg ? emit(out, name, "ic_launcher_foreground.png", lg, px, 0.58f, false, false) : emit_disc(out, name, "ic_launcher_foreground.png", px);
		n += r > 0;
	}
	/* iOS: the home screen's 60 pt icon at 2x and 3x (Info.plist CFBundleIconFiles AppIcon60x60; the system rounds the
	 * corners), the logo across 88% on black */
	static int const ios[2] = { 2, 3 };
	for (int i = 0; i < 2; i++) {
		if (r < 0) {
			break;
		}
		snprintf(name, sizeof name, "AppIcon60x60@%dx.png", ios[i]);
		r = emit(out, "ios", name, lg, 60 * ios[i], 0.88f, false, false);
		n += r > 0;
	}
	/* Steam's page background (1438 x 810) and header capsule (920 x 430): the title picture whole on black, nothing cut;
	 * not made without the disc */
	bust_icon_image title;
	if (r >= 0 && bust_icon_title_image(a, &title)) {
		r = emit_wh(out, "steam", "page_background.png", &title, 1438, 810, 1.0f, false, false);
		n += r > 0;
		if (r >= 0) {
			r = emit_wh(out, "steam", "header_capsule.png", &title, 920, 430, 1.0f, false, false); n += r > 0;
		}
		bust_icon_free(&title);
	}
	bust_icon_free(&save);
	bust_icon_free(&logo);
	return r < 0 ? -1 : n;
}
