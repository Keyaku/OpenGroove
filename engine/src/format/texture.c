/* texture.c — see texture.h. */
#include "texture.h"

#include <string.h>

#include "formats.h"

/* Copies the TIM's CLUT into the texture: one row of 256 entries per
 * palette row, so an 8bpp index (0..255) can address any entry. */
static bool tex_copy_clut(bust_texture *const t, tim_info const *const ti)
{
	t->clut_count = ti->clut_h;
	t->clut = bust_calloc((size_t)t->clut_count * 256, sizeof(u16));
	if (!t->clut) {
		return false;
	}
	/* A row holds 256 entries; a wider CLUT block (none on the disc) keeps its first 256 rather than overrunning the row. */
	u32 const cw = ti->clut_w < 256 ? ti->clut_w : 256;
	for (u32 row = 0; row < ti->clut_h; row++) {
		for (u32 i = 0; i < cw; i++) {
			t->clut[(size_t)row * 256 + i] =
				le16(ti->clut + ((size_t)row * ti->clut_w + i) * 2);
		}
	}
	return true;
}

/* 24bpp TIMs store one pixel as three bytes (R,G,B). The result is the same
 * shape as the 16bpp path: a direct RGBA8 plane. */
static bool tex_decode_24bpp(bust_texture *const t, tim_info const *const ti)
{
	t->rgba = bust_alloc((size_t)t->w * t->h * 4);
	if (!t->rgba) {
		return false;
	}
	for (u32 y = 0; y < t->h; y++) {
		for (u32 x = 0; x < t->w; x++) {
			u8 const *const src = ti->pixels + ((size_t)y * t->w + x) * 3;
			u8 *const dst = t->rgba + ((size_t)y * t->w + x) * 4;
			dst[0] = src[0];
			dst[1] = src[1];
			dst[2] = src[2];
			dst[3] = 255;
		}
	}
	return true;
}


bool bust_tim_decode(void const *const tim, size_t const tim_size, bust_texture *const out)
{
	memset(out, 0, sizeof(*out));
	if (!tim) {
		return false;
	}
	tim_info ti;
	if (!tim_parse((u8 const *)tim, tim_size, &ti)) {
		return false;
	}

	bust_texture t;
	memset(&t, 0, sizeof(t));
	switch (ti.pmode) {
	case 0: t.w = ti.image_w * 4; t.h = ti.image_h; break;
	case 1: t.w = ti.image_w * 2; t.h = ti.image_h; break;
	case 2:
	case 3: t.w = ti.image_w; t.h = ti.image_h; break;
	default: return false;
	}
	if (t.w == 0 || t.h == 0) {
		return false;
	}

	if (ti.pmode == 0 || ti.pmode == 1) {
		if (!ti.has_clut || ti.clut_h == 0 || ti.clut_w == 0) {
			return false;
		}
		t.index = bust_alloc((size_t)t.w * t.h);
		if (!t.index) {
			return false;
		}
		if (ti.pmode == 0) {
			/* 4 texels per 16-bit word, lowest nibble first. */
			for (u32 y = 0; y < t.h; y++) {
				for (u32 x = 0; x < t.w; x++) {
					u16 const word = le16(ti.pixels + ((size_t)y * ti.image_w + (x >> 2)) * 2);
					t.index[(size_t)y * t.w + x] = (u8)((word >> ((x & 3) * 4)) & 0xf);
				}
			}
		} else {
			for (u32 y = 0; y < t.h; y++) {
				for (u32 x = 0; x < t.w; x++) {
					t.index[(size_t)y * t.w + x] = ti.pixels[(size_t)y * t.w + x];
				}
			}
		}
		t.direct = false;
		if (!tex_copy_clut(&t, &ti)) {
			bust_free(t.index);
			return false;
		}
	} else {
		t.direct = true;
		t.clut_count = 0;
		if (ti.pmode == 2) {
			t.rgba = bust_alloc((size_t)t.w * t.h * 4);
			if (!t.rgba) {
				return false;
			}
			for (u32 y = 0; y < t.h; y++) {
				for (u32 x = 0; x < t.w; x++) {
					u16 const c = le16(ti.pixels + ((size_t)y * t.w + x) * 2);
					u32 const stp = (c >> 15) & 1;
					u32 const rgb = c & 0x7fff;
					u8 *const dst = t.rgba + ((size_t)y * t.w + x) * 4;
					dst[0] = bust_expand5(c & 0x1f);
					dst[1] = bust_expand5((c >> 5) & 0x1f);
					dst[2] = bust_expand5((c >> 10) & 0x1f);
					dst[3] = (u8)(!rgb && !stp ? 0 : (stp ? 254 : 255));
				}
			}
		} else {
			if (!tex_decode_24bpp(&t, &ti)) {
				return false;
			}
		}
	}

	*out = t;
	return true;
}

bool bust_texture_crop(bust_texture *const t, u32 const x, u32 const y, u32 const w, u32 const h)
{
	if (t->direct || !t->index || !w || !h || x >= t->w || y >= t->h || w > t->w - x || h > t->h - y) {
		return false;
	}
	u8 *const part = bust_alloc((size_t)w * h);
	if (!part) {
		return false;
	}
	for (u32 row = 0; row < h; row++) {
		memcpy(part + (size_t)row * w, t->index + (size_t)(y + row) * t->w + x, w);
	}
	bust_free(t->index);
	t->index = part;
	t->w = w;
	t->h = h;
	return true;
}

void bust_texture_free(bust_texture *const t)
{
	if (!t) {
		return;
	}
	bust_free(t->index);
	bust_free(t->rgba);
	bust_free(t->nib);
	bust_free(t->clut);
	bust_free(t->scaled);
	memset(t, 0, sizeof(*t));
}
