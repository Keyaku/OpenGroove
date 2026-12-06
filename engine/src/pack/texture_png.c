/* texture_png.c — see texture_png.h. */
#include "texture_png.h"

#include <string.h>

#include "png.h"

bool bust_texture_encode(bust_texture const *const t, bust_texture_pngs *const out)
{
	memset(out, 0, sizeof(*out));
	if (!t || !t->w || !t->h) {
		return false;
	}
	if (t->direct) {
		if (!t->rgba) {
			return false;
		}
		out->main_png = bust_png_encode(t->rgba, t->w, t->h, 4, &out->main_len);
		return out->main_png != NULL;
	}
	if (!t->index || !t->clut || !t->clut_count) {
		return false;
	}
	out->main_png = bust_png_encode(t->index, t->w, t->h, 1, &out->main_len);
	size_t const n = (size_t)t->clut_count * 256;
	u8 *const pal = bust_alloc(n * 4);
	if (!out->main_png || !pal) {
		bust_free(out->main_png);
		bust_free(pal);
		memset(out, 0, sizeof(*out));
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		u16 c = t->clut[i];
		u32 const stp = (c >> 15) & 1, rgb = c & 0x7fff;
		pal[i * 4 + 0] = bust_expand5(c & 0x1f);
		pal[i * 4 + 1] = bust_expand5((c >> 5) & 0x1f);
		pal[i * 4 + 2] = bust_expand5((c >> 10) & 0x1f);
		pal[i * 4 + 3] = (u8)(!rgb && !stp ? 0 : (stp ? 254 : 255));
	}
	out->pal_png = bust_png_encode(pal, 256, t->clut_count, 4, &out->pal_len);
	bust_free(pal);
	if (!out->pal_png) {
		bust_free(out->main_png);
		memset(out, 0, sizeof(*out));
		return false;
	}
	return true;
}

bool bust_texture_decode(u8 const *const main_png, size_t const main_len, u8 const *const pal_png, size_t const pal_len,
	bust_texture *const out)
{
	memset(out, 0, sizeof(*out));
	bust_image im;
	if (!bust_png_decode(main_png, main_len, &im)) {
		return false;
	}
	out->w = im.width;
	out->h = im.height;
	if (!pal_png) {
		if (im.channels != 4) {
			bust_free(im.pixels); return false;
		}
		out->direct = true;
		out->rgba = im.pixels;
		return true;
	}
	if (im.channels != 1) {
		bust_free(im.pixels); return false;
	}
	out->index = im.pixels;
	bust_image pal;
	if (!bust_png_decode(pal_png, pal_len, &pal)) {
		bust_texture_free(out); return false;
	}
	if (pal.channels != 4 || pal.width != 256) {
		bust_free(pal.pixels); bust_texture_free(out); return false;
	}
	out->clut_count = pal.height;
	out->clut = bust_alloc((size_t)pal.height * 256 * sizeof(u16));
	if (!out->clut) {
		bust_free(pal.pixels); bust_texture_free(out); return false;
	}
	for (size_t i = 0; i < (size_t)pal.height * 256; i++) {
		u8 const *const p = pal.pixels + i * 4;
		u16 c = 0;
		if (p[3] != 0) {
			c = (u16)((p[0] >> 3) | ((p[1] >> 3) << 5) | ((p[2] >> 3) << 10) | (p[3] == 254 ? 0x8000 : 0));
		}
		out->clut[i] = c;
	}
	bust_free(pal.pixels);
	return true;
}
