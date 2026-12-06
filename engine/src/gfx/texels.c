/* texels.c — the kinds of texel a texture holds where (texels.h). */
#include "texels.h"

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

void bust_texels_cells(bust_texels *const k, bust_texture const *const t, int const tw, int const th, int const rows, int x, int y, int w, int h, u32 *const count)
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
	if (fresh) {
		k->wide = wide;
		k->kind_rows = wide ? rows : 0;
		if (wide) {
			k->kinds = bust_calloc(nc * (size_t)rows, 1);
		} else {
			k->cells16 = bust_calloc(nc, sizeof(u16));
		}
		x = y = 0; w = tw; h = th;
		changed = true;
	}
	if (wide ? !k->kinds : !k->cells16) {
		return;
	}
	for (int cy = y >> CELL_SHIFT; cy <= (y + h - 1) >> CELL_SHIFT; cy++) {
		for (int cx = x >> CELL_SHIFT; cx <= (x + w - 1) >> CELL_SHIFT; cx++) {
			size_t const c = (size_t)cy * cw + cx;
			int const y1 = (cy + 1) << CELL_SHIFT < th ? (cy + 1) << CELL_SHIFT : th, x1 = (cx + 1) << CELL_SHIFT < tw ? (cx + 1) << CELL_SHIFT : tw;
			if (wide) {
				for (int r = 0; r < rows; r++) {
					u16 const *const pal = t->clut + (size_t)r * 256;
					u8 kk = 0;
					for (int ty = cy << CELL_SHIFT; ty < y1; ty++) {
						for (int tx = cx << CELL_SHIFT; tx < x1; tx++) {
							kk |= (u8)entry_kind(pal[t->index[(size_t)ty * tw + tx]]);
						}
					}
					if (k->kinds[(size_t)r * nc + c] != kk) {
						k->kinds[(size_t)r * nc + c] = kk; changed = true;
					}
				}
				continue;
			}
			u16 m = 0;
			if (t->direct) {
				for (int ty = cy << CELL_SHIFT; ty < y1; ty++) {
					for (int tx = cx << CELL_SHIFT; tx < x1; tx++) {
						u8 const a = t->rgba[((size_t)ty * tw + tx) * 4 + 3];
						m |= a == 0 ? BUST_TEXELS_CLEAR : a == 254 ? BUST_TEXELS_STP : BUST_TEXELS_OPAQUE;
					}
				}
			} else {
				for (int ty = cy << CELL_SHIFT; ty < y1; ty++) {
					u8 const *const row = t->index + (size_t)ty * tw;
					for (int tx = cx << CELL_SHIFT; tx < x1; tx++) {
						m |= (u16)(1u << row[tx]);
					}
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

int bust_texels_of(bust_texels const *const k, int const mode, int const tw, int const th, int const rows, int const row, int u0, int v0, int u1, int v1)
{
	/* the cells a mode reads: a direct texture's and the narrow form's in cells16, the wide form's in kinds */
	if (!mode || (mode != 2 && k->wide ? !k->kinds : !k->cells16)) {
		return BUST_TEXELS_ALL;
	}
	if (u0 < 0 || v0 < 0 || u1 >= tw || v1 >= th || u1 < u0 || v1 < v0) {
		u0 = v0 = 0; u1 = tw - 1; v1 = th - 1;
	}
	int const cw = (tw + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT, ch = (th + (1 << CELL_SHIFT) - 1) >> CELL_SHIFT;
	int const cx0 = u0 >> CELL_SHIFT, cx1 = u1 >> CELL_SHIFT, cy0 = v0 >> CELL_SHIFT, cy1 = v1 >> CELL_SHIFT;
	int kinds = 0;
	if (mode == 2) {
		for (int cy = cy0; cy <= cy1; cy++) {
			for (int cx = cx0; cx <= cx1; cx++) {
				kinds |= k->cells16[(size_t)cy * cw + cx];
			}
		}
		return kinds;
	}
	if (row < 0 || row >= rows || row >= k->trans_rows || !k->trans) {
		return BUST_TEXELS_ALL;
	}
	if (k->wide) {
		if (row >= k->kind_rows) {
			return BUST_TEXELS_ALL;
		}
		u8 const *const kr = k->kinds + (size_t)row * cw * ch;
		for (int cy = cy0; cy <= cy1; cy++) {
			for (int cx = cx0; cx <= cx1; cx++) {
				kinds |= kr[(size_t)cy * cw + cx];
			}
		}
		return kinds;
	}
	/* the entries the cells use, against the row's transparent ones and its STP ones */
	u16 m = 0;
	for (int cy = cy0; cy <= cy1; cy++) {
		for (int cx = cx0; cx <= cx1; cx++) {
			m |= k->cells16[(size_t)cy * cw + cx];
		}
	}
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
