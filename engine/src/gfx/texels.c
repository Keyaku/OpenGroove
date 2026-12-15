/* texels.c — the kinds of texel a texture holds where (texels.h). */
#include "texels.h"
#include "upscale.h"

#include <string.h>

enum { CELL_SHIFT = 2 };   /* cells of 4 x 4 texels: 8 x 8 leave a third more polygons with a transparent texel */

void bust_texels_free(bust_texels *const k)
{
	bust_free(k->cells16);
	bust_free(k->kinds);
	bust_free(k->trans);
	k->cells16 = NULL;
	k->kinds = NULL;
	k->trans = NULL;
	k->wide = false;
	k->kind_rows = k->trans_rows = 0;
}

/* a palette entry's kind: colour 0 transparent, bit 15 the STP bit */
static inline int entry_kind(u16 const c) { return c == 0 ? BUST_TEXELS_CLEAR : c & 0x8000 ? BUST_TEXELS_STP : BUST_TEXELS_OPAQUE; }

/* The rows' transparent and STP entries (eight u64 a row), for the caller to free. */
static u64 *rows_kinds(bust_texture const *const t, int const rows)
{
	u64 *const tr = bust_calloc((size_t)rows * 8, sizeof(u64));
	if (!tr) {
		return NULL;
	}
	for (int r = 0; r < rows; r++) {
		for (int i = 0; i < 256; i++) {
			int const k = entry_kind(t->clut[(size_t)r * 256 + i]);
			if (k != BUST_TEXELS_OPAQUE) {
				tr[r * 8 + (k == BUST_TEXELS_STP ? 4 : 0) + (i >> 6)] |= (u64)1 << (i & 63);
			}
		}
	}
	return tr;
}

void bust_texels_palette(bust_texels *const k, bust_texture const *const t, int const rows, u32 *const count)
{
	if (t->direct || !t->clut || rows <= 0) {
		return;
	}
	u64 *const tr = rows_kinds(t, rows);
	if (!tr) {
		return;
	}
	if (!k->trans || k->trans_rows != rows || memcmp(k->trans, tr, (size_t)rows * 8 * sizeof(u64))) {
		k->ver = ++*count;
	}
	bust_free(k->trans);
	k->trans = tr;
	k->trans_rows = rows;
}

bool bust_texels_palette_keeps(bust_texels const *const k, bust_texture const *const t, int const rows)
{
	if (!k->wide || !k->trans || k->trans_rows != rows || !t->clut) {
		return true;
	}
	u64 *const tr = rows_kinds(t, rows);
	bool const same = tr && !memcmp(k->trans, tr, (size_t)rows * 8 * sizeof(u64));
	bust_free(tr);
	return same;
}

/* The texels the back end holds of the cell x0..x1, y0..y1 (the ends past the last) of a tw x th texture it keeps at
 * `scale` times its size: the cell's new texels from the part gfx.c is sending (bust_texture.patch) or from the scaled plane
 * it holds (not its stand-in, whose texels are the texture's repeated), *s a texel, rows *stride apart, an index under
 * *mask; where neither has the whole cell, and for a texture kept as it is, its own texels (*s 1). What gpu_draw.c bust_gpu_scaled_part and bust_gpu_plane hand the back end. */
static u8 const *cell_texels(bust_texture const *const t, int const tw, int const th, int const scale, int const x0, int const y0, int const x1, int const y1,
	size_t *const stride, int *const s, u8 *const mask)
{
	*s = 1; *stride = (size_t)tw; *mask = 0xff;
	if (scale > 1 && scale == t->scale && tw == (int)t->w && th == (int)t->h) {
		if (t->patch) {
			int const ox = ((x0 - t->patch_at[0]) % tw + tw) % tw, oy = ((y0 - t->patch_at[1]) % th + th) % th;
			if (ox + (x1 - x0) <= t->patch_at[2] && oy + (y1 - y0) <= t->patch_at[3]) {
				*s = scale; *stride = (size_t)t->patch_at[2] * (size_t)scale; *mask = t->classed ? BUST_UPSCALE_INDEX_MASK : 0xff;
				return t->patch + (size_t)oy * (size_t)scale * *stride + (size_t)ox * (size_t)scale;
			}
		}
		if (t->scaled && t->real) {
			*s = scale; *stride = (size_t)tw * (size_t)scale; *mask = t->classed ? BUST_UPSCALE_INDEX_MASK : 0xff;
			return t->scaled + (size_t)y0 * (size_t)scale * *stride + (size_t)x0 * (size_t)scale;
		}
	}
	return t->index + (size_t)y0 * (size_t)tw + (size_t)x0;
}

void bust_texels_cells(bust_texels *const k, bust_texture const *const t, int const tw, int const th, int const rows, int const scale, int x, int y, int w, int h,
	u32 *const count)
{
	int const cw = (tw + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT, ch = (th + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT;
	size_t const nc = (size_t)cw * ch;
	bool changed = false;
	if (t->direct ? !t->rgba : !t->index) {
		return;
	}
	bool wide = k->wide, fresh = !k->cells16 && !k->kinds;
	if (!t->direct && !wide) {   /* an index over 15 in what changed: the wide form, every cell again */
		for (int ty = fresh ? 0 : y; ty < (fresh ? th : y + h); ty++) {
			if (wide) {
				break;
			}
			u8 const *const row = t->index + (size_t)ty * tw;
			u8 any = 0;   /* a row's indices together: no branch a texel */
			for (int tx = fresh ? 0 : x; tx < (fresh ? tw : x + w); tx++) {
				any |= row[tx];
			}
			wide = any > 15;
		}
		if (wide && !fresh) {
			bust_free(k->cells16); k->cells16 = NULL; fresh = true;
		}
	}
	if (wide && (!t->clut || rows <= 0)) {
		return;
	}
	if (wide && k->kinds && k->kind_rows != rows) {
		bust_free(k->kinds); k->kinds = NULL; fresh = true;
	}
	/* a scaled texture's cells outside the rectangle, when its plane is not at hand: what the back end holds there is not
	 * known here */
	bool const all = x <= 0 && y <= 0 && x + w >= tw && y + h >= th;
	bool const blind = scale > 1 && !t->direct && t->real && !(t->scaled && scale == t->scale) && !all;
	if (all) {
		k->scaled = false;
	}
	if (fresh) {
		k->wide = wide;
		k->kind_rows = wide ? rows : 0;
		if (wide) {
			k->kinds = bust_calloc(nc * (size_t)rows, 1);
		} else {
			k->cells16 = bust_calloc(nc, sizeof(u16));
		}
		if (!blind) {
			x = y = 0; w = tw; h = th;
		} else if (wide && k->kinds) {   /* every kind there, until an upload of the whole texture tells */
			memset(k->kinds, BUST_TEXELS_ALL, nc * (size_t)rows);
		} else if (k->cells16) {
			memset(k->cells16, 0xff, nc * sizeof(u16));
		}
		changed = true;
	}
	if (wide ? !k->kinds : !k->cells16) {
		return;
	}
	for (int cy = y >> CELL_SHIFT; cy <= (y + h - 1) >> CELL_SHIFT; cy++) {
		for (int cx = x >> CELL_SHIFT; cx <= (x + w - 1) >> CELL_SHIFT; cx++) {
			size_t const c = (size_t)cy * cw + cx;
			int const y0 = cy << CELL_SHIFT, x0 = cx << CELL_SHIFT;
			int const y1 = (cy + 1) << CELL_SHIFT < th ? (cy + 1) << CELL_SHIFT : th, x1 = (cx + 1) << CELL_SHIFT < tw ? (cx + 1) << CELL_SHIFT : tw;
			if (t->direct) {
				u16 m = 0;
				for (int ty = y0; ty < y1; ty++) {
					for (int tx = x0; tx < x1; tx++) {
						u8 const a = t->rgba[((size_t)ty * tw + tx) * 4 + 3];
						m |= a == 0 ? BUST_TEXELS_CLEAR : a == 254 ? BUST_TEXELS_STP : BUST_TEXELS_OPAQUE;
					}
				}
				if (k->cells16[c] != m) {
					k->cells16[c] = m; changed = true;
				}
				continue;
			}
			size_t stride;
			int s;
			u8 mask;
			u8 const *const src = cell_texels(t, tw, th, scale, x0, y0, x1, y1, &stride, &s, &mask);
			int const nx = (x1 - x0) * s, ny = (y1 - y0) * s;
			/* a scaled texture's cell that the rectangle only crosses, its plane not at hand: the back end keeps the rest of
			 * it as it was, so its kinds join the cell's */
			bool const joins = scale > 1 && s == 1 && t->real && !(x0 >= x && y0 >= y && x1 <= x + w && y1 <= y + h);
			k->scaled |= s > 1;
			if (wide) {
				for (int r = 0; r < rows; r++) {
					u16 const *const pal = t->clut + (size_t)r * 256;
					u8 kk = joins ? k->kinds[(size_t)r * nc + c] : 0;
					for (int ty = 0; ty < ny; ty++) {
						for (int tx = 0; tx < nx; tx++) {
							kk |= (u8)entry_kind(pal[src[(size_t)ty * stride + (size_t)tx] & mask]);
						}
					}
					if (k->kinds[(size_t)r * nc + c] != kk) {
						k->kinds[(size_t)r * nc + c] = kk; changed = true;
					}
				}
				continue;
			}
			u16 m = joins ? k->cells16[c] : 0;
			for (int ty = 0; ty < ny; ty++) {
				u8 const *const row = src + (size_t)ty * stride;
				for (int tx = 0; tx < nx; tx++) {
					m |= (u16)(1u << ((row[tx] & mask) & 15));
				}
			}
			if (k->cells16[c] != m) {
				k->cells16[c] = m; changed = true;
			}
		}
	}
	if (changed) {
		k->ver = ++*count;
	}
}

/* The texels a0..a1 of an axis n long, wrapped into it: the one or two ranges of it they are, r[i][0]..r[i][1]; all of it
 * when they span it. */
static int axis_ranges(int const a0, int const a1, int const n, int r[2][2])
{
	if (a1 - a0 + 1 >= n) {
		r[0][0] = 0; r[0][1] = n - 1;
		return 1;
	}
	int const s = ((a0 % n) + n) % n, e = s + (a1 - a0);
	r[0][0] = s; r[0][1] = e < n ? e : n - 1;
	if (e < n) {
		return 1;
	}
	r[1][0] = 0; r[1][1] = e - n;
	return 2;
}

int bust_texels_of(bust_texels const *const k, int const mode, int const tw, int const th, int const rows, int const row, int u0, int v0, int u1, int v1)
{
	/* the cells a mode reads: a direct texture's and the narrow form's in cells16, the wide form's in kinds */
	if (!mode || (mode != 2 && k->wide ? !k->kinds : !k->cells16) || tw <= 0 || th <= 0) {
		return BUST_TEXELS_ALL;
	}
	if (u1 < u0 || v1 < v0) {
		u0 = v0 = 0; u1 = tw - 1; v1 = th - 1;
	}
	if (mode != 2 && (row < 0 || row >= rows || row >= k->trans_rows || !k->trans || (k->wide && row >= k->kind_rows))) {
		return BUST_TEXELS_ALL;
	}
	int const cw = (tw + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT, ch = (th + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT;
	int xr[2][2], yr[2][2];
	int const nx = axis_ranges(u0, u1, tw, xr), ny = axis_ranges(v0, v1, th, yr);
	bool const bytes = mode != 2 && k->wide;   /* the wide form's kinds, a byte a cell; else cells16 */
	u8 const *const kr = bytes ? k->kinds + (size_t)row * cw * ch : NULL;
	u32 m = 0;
	for (int iy = 0; iy < ny; iy++) {
		for (int ix = 0; ix < nx; ix++) {
			int const cx0 = xr[ix][0] >> CELL_SHIFT, cx1 = xr[ix][1] >> CELL_SHIFT;
			for (int cy = yr[iy][0] >> CELL_SHIFT; cy <= yr[iy][1] >> CELL_SHIFT; cy++) {
				for (int cx = cx0; cx <= cx1; cx++) {
					m |= bytes ? kr[(size_t)cy * cw + cx] : k->cells16[(size_t)cy * cw + cx];
				}
			}
		}
	}
	if (mode == 2 || bytes) {
		return (int)m;   /* the kinds themselves */
	}
	/* the entries the cells use, against the row's transparent ones and its STP ones */
	int kinds = 0;
	u16 const tr = (u16)k->trans[(size_t)row * 8], st = (u16)k->trans[(size_t)row * 8 + 4];
	if (m & tr) {
		kinds |= BUST_TEXELS_CLEAR;
	}
	if (m & st) {
		kinds |= BUST_TEXELS_STP;
	}
	if (m & (u16)~(tr | st)) {
		kinds |= BUST_TEXELS_OPAQUE;
	}
	return kinds;
}

int bust_texels_memo_of(bust_texels_memo *const m, u32 const id, bust_texels const *const k, int const mode, int const tw, int const th, int const rows, int const row, int const u0, int const v0, int const u1, int const v1)
{
	/* a value its entry's field cannot hold: not kept */
	if (u0 < -32768 || v0 < -32768 || u1 > 32767 || v1 > 32767 || u0 > 32767 || v0 > 32767 || u1 < -32768 || v1 < -32768
		|| row < 0 || row > 65535 || tw < 0 || tw > 65535 || th < 0 || th > 65535 || rows < 0 || rows > 65535 || mode < 0 || mode > 255) {
		return bust_texels_of(k, mode, tw, th, rows, row, u0, v0, u1, v1);
	}
	u32 const h = (id * 0x9e3779b1u) ^ ((u32)row * 0x85ebca6bu) ^ (((u32)(u16)u0 | (u32)(u16)v0 << 16) * 0xc2b2ae35u) ^ (((u32)(u16)u1 | (u32)(u16)v1 << 16) * 0x27d4eb2fu);
	bust_texels_memo_entry *const e = &m->e[(h >> 16) % BUST_TEXELS_MEMO];
	if (e->id == id && e->ver == k->ver && e->box[0] == u0 && e->box[1] == v0 && e->box[2] == u1 && e->box[3] == v1 && e->row == row
		&& e->tw == tw && e->th == th && e->rows == rows && e->mode == mode) {
		return e->kinds;
	}
	int const kinds = bust_texels_of(k, mode, tw, th, rows, row, u0, v0, u1, v1);
	e->id = id; e->ver = k->ver;
	e->box[0] = (s16)u0; e->box[1] = (s16)v0; e->box[2] = (s16)u1; e->box[3] = (s16)v1;
	e->row = (u16)row; e->tw = (u16)tw; e->th = (u16)th; e->rows = (u16)rows; e->mode = (u8)mode; e->kinds = (u8)kinds;
	return kinds;
}
