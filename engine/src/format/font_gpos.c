/* font_gpos.c — kerning from the GPOS table (the OpenType specification, "GPOS — Glyph Positioning Table"): the lookups
 * of every 'kern' feature (any script and language, each lookup once), pair adjustment (lookup type 2, formats 1 and 2)
 * directly or through an extension (type 9). A pair's kerning is the first glyph's x advance change plus the second's x
 * placement, summed over the lookups, the first subtable that holds the pair in each. Contextual and other positioning
 * features are not applied (they are not pair kerning). */
#include <string.h>

#include "font_int.h"

enum { MAX_KERN_LOOKUPS = 256 };

static bool rd(bust_font const *const f, u32 const at, u32 *const v)
{
	if (!font_in(f, at, 2)) {
		return false;
	}
	*v = be16(f->data + at);
	return true;
}

void font_gpos_open(bust_font *const f, u32 const off, u32 const len)
{
	u32 major, flo, llo, n;
	if (len < 10 || !rd(f, off, &major) || major != 1 || !rd(f, off + 6, &flo) || !rd(f, off + 8, &llo)) {
		return;
	}
	u32 const features = off + flo;
	if (!rd(f, features, &n)) {
		return;
	}
	u16 found[MAX_KERN_LOOKUPS];
	int count = 0;
	for (u32 i = 0; i < n; i++) {
		u32 const rec = features + 2 + 6 * i;
		u32 fo, k;
		if (!font_in(f, rec, 6) || memcmp(f->data + rec, "kern", 4)) {
			continue;
		}
		if (!rd(f, rec + 4, &fo) || !rd(f, features + fo + 2, &k)) {
			continue;
		}
		for (u32 j = 0; j < k; j++) {
			u32 li;
			if (!rd(f, features + fo + 4 + 2 * j, &li)) {
				break;
			}
			bool dup = false;
			for (int q = 0; q < count; q++) {
				dup |= found[q] == li;
			}
			if (!dup && count < MAX_KERN_LOOKUPS) {
				found[count++] = (u16)li;
			}
		}
	}
	if (!count) {
		return;
	}
	f->kern_lookups = bust_alloc((size_t)count * sizeof(u16));
	if (!f->kern_lookups) {
		return;
	}
	/* in lookup-list order, as a shaper applies them */
	for (int a = 1; a < count; a++) {
		for (int b = a; b > 0; b--) {
			if (found[b - 1] <= found[b]) {
				break;
			}
			u16 const t = found[b]; found[b] = found[b - 1]; found[b - 1] = t;
		}
	}
	memcpy(f->kern_lookups, found, (size_t)count * sizeof(u16));
	f->kern_lookup_count = count;
	f->gpos = off;
	f->gpos_len = len;
	f->gpos_lookups = off + llo;
}

void font_gpos_free(bust_font *const f)
{
	bust_free(f->kern_lookups);
	f->kern_lookups = NULL;
	f->kern_lookup_count = 0;
}

/* The coverage index of a glyph, -1 when not covered. */
static int coverage(bust_font const *const f, u32 const t, u32 const g)
{
	u32 format, n;
	if (!rd(f, t, &format) || !rd(f, t + 2, &n)) {
		return -1;
	}
	if (format == 1) {
		if (!font_in(f, t + 4, 2 * n)) {
			return -1;
		}
		u32 lo = 0, hi = n;
		while (lo < hi) {
			u32 const mid = (lo + hi) / 2, v = be16(f->data + t + 4 + 2 * mid);
			if (v < g) {
				lo = mid + 1;
			} else if (v > g) {
				hi = mid;
			} else {
				return (int)mid;
			}
		}
	} else if (format == 2) {
		if (!font_in(f, t + 4, 6 * n)) {
			return -1;
		}
		u32 lo = 0, hi = n;
		while (lo < hi) {
			u32 const mid = (lo + hi) / 2, r = t + 4 + 6 * mid, s = be16(f->data + r), e = be16(f->data + r + 2);
			if (g < s) {
				hi = mid;
			} else if (g > e) {
				lo = mid + 1;
			} else {
				return (int)(be16(f->data + r + 4) + (g - s));
			}
		}
	}
	return -1;
}

/* A glyph's class in a ClassDef (0 when not listed). */
static u32 class_of(bust_font const *const f, u32 const t, u32 const g)
{
	u32 format, a, b;
	if (!rd(f, t, &format)) {
		return 0;
	}
	if (format == 1) {
		if (!rd(f, t + 2, &a) || !rd(f, t + 4, &b) || g < a || g - a >= b) {
			return 0;
		}
		u32 c;
		return rd(f, t + 6 + 2 * (g - a), &c) ? c : 0;
	}
	if (format == 2) {
		if (!rd(f, t + 2, &a) || !font_in(f, t + 4, 6 * a)) {
			return 0;
		}
		u32 lo = 0, hi = a;
		while (lo < hi) {
			u32 const mid = (lo + hi) / 2, r = t + 4 + 6 * mid, s = be16(f->data + r), e = be16(f->data + r + 2);
			if (g < s) {
				hi = mid;
			} else if (g > e) {
				lo = mid + 1;
			} else {
				return be16(f->data + r + 4);
			}
		}
	}
	return 0;
}

static u32 value_size(u32 const vf)
{
	u32 n = 0;
	for (u32 b = vf & 0xff; b; b >>= 1) {
		n += b & 1;
	}
	return 2 * n;
}

/* A value record's field (0x01 XPlacement, 0x04 XAdvance, ...), 0 when the format lacks it. */
static int value_field(bust_font const *const f, u32 const rec, u32 const vf, u32 const bit)
{
	if (!(vf & bit)) {
		return 0;
	}
	u32 const at = rec + value_size(vf & (bit - 1));
	return font_in(f, at, 2) ? be16s(f->data + at) : 0;
}

/* One PairPos subtable: true when it holds the pair (its adjustment in *v). */
static bool pair_pos(bust_font const *const f, u32 st, u32 const l, u32 const r, int *const v)
{
	u32 format, co, vf1, vf2;
	if (!rd(f, st, &format) || !rd(f, st + 2, &co) || !rd(f, st + 4, &vf1) || !rd(f, st + 6, &vf2)) {
		return false;
	}
	int const ci = coverage(f, st + co, l);
	if (ci < 0) {
		return false;
	}
	u32 const s1 = value_size(vf1), rs = s1 + value_size(vf2);
	if (format == 1) {
		u32 sets, so, n;
		if (!rd(f, st + 8, &sets) || (u32)ci >= sets || !rd(f, st + 10 + 2 * (u32)ci, &so)) {
			return false;
		}
		u32 const ps = st + so;
		if (!rd(f, ps, &n) || !font_in(f, ps + 2, n * (2 + rs))) {
			return false;
		}
		u32 lo = 0, hi = n;
		while (lo < hi) {
			u32 const mid = (lo + hi) / 2, rec = ps + 2 + mid * (2 + rs), g = be16(f->data + rec);
			if (g < r) {
				lo = mid + 1;
			} else if (g > r) {
				hi = mid;
			} else {
				*v = value_field(f, rec + 2, vf1, 0x04) + value_field(f, rec + 2 + s1, vf2, 0x01); return true;
			}
		}
		return false;
	}
	if (format == 2) {
		u32 cd1, cd2, n1, n2;
		if (!rd(f, st + 8, &cd1) || !rd(f, st + 10, &cd2) || !rd(f, st + 12, &n1) || !rd(f, st + 14, &n2)) {
			return false;
		}
		u32 const c1 = class_of(f, st + cd1, l), c2 = class_of(f, st + cd2, r);
		if (c1 >= n1 || c2 >= n2) {
			return false;
		}
		u32 const rec = st + 16 + (c1 * n2 + c2) * rs;
		if (!font_in(f, rec, rs)) {
			return false;
		}
		*v = value_field(f, rec, vf1, 0x04) + value_field(f, rec + s1, vf2, 0x01);
		return true;
	}
	return false;
}

bool font_gpos_kerning(bust_font const *const f, int const left, int const right, int *const value)
{
	*value = 0;
	if (left < 0 || right < 0) {
		return false;
	}
	bool any = false;
	for (int i = 0; i < f->kern_lookup_count; i++) {
		u32 lo, type, subs;
		if (!rd(f, f->gpos_lookups + 2 + 2u * f->kern_lookups[i], &lo)) {
			continue;
		}
		u32 const lk = f->gpos_lookups + lo;
		if (!rd(f, lk, &type) || !rd(f, lk + 4, &subs)) {
			continue;
		}
		for (u32 k = 0; k < subs; k++) {
			u32 so, t = type;
			if (!rd(f, lk + 6 + 2 * k, &so)) {
				break;
			}
			u32 st = lk + so;
			if (t == 9) {   /* extension: format 1, the real type, a 32-bit offset from the extension subtable */
				u32 fmt;
				if (!rd(f, st, &fmt) || fmt != 1 || !rd(f, st + 2, &t) || !font_in(f, st + 4, 4)) {
					continue;
				}
				st += be32(f->data + st + 4);
			}
			int v;
			if (t == 2 && pair_pos(f, st, (u32)left, (u32)right, &v)) {
				*value += v; any = true; break;
			}
		}
	}
	return any;
}
