#include "formats.h"

#include <math.h>
#include <string.h>

/* ── DFS_ ──────────────────────────────────────────────────────────────────── */

bool dfs_open(dfs_archive *const a, u8 const *const data, size_t const size)
{
	memset(a, 0, sizeof(*a));
	if (size < 8 || memcmp(data, "DFS_", 4) != 0) {
		return false;
	}
	u32 count = le32(data + 4);
	if (count > (size - 8) / 8) {
		return false;
	}
	a->data = data;
	a->size = size;
	a->count = count;
	a->entries = bust_calloc(count ? count : 1, sizeof(dfs_entry));
	if (!a->entries) {
		a->count = 0; return false;
	}
	for (u32 i = 0; i < count; i++) {
		a->entries[i].off = le32(data + 8 + 8 * i);
		a->entries[i].size = le32(data + 12 + 8 * i);
		if (a->entries[i].off > size || a->entries[i].size > size - a->entries[i].off) {
			dfs_close(a);
			return false;
		}
	}
	return true;
}

void dfs_close(dfs_archive *const a)
{
	if (!a) {
		return;
	}
	bust_free(a->entries);
	a->entries = NULL;
	a->count = 0;
}

u8 const *dfs_entry_data(dfs_archive const *const a, u32 const index, u32 *const size_out)
{
	if (index >= a->count) {
		return NULL;
	}
	if (size_out) {
		*size_out = a->entries[index].size;
	}
	return a->data + a->entries[index].off;
}

/* ── BPE_ ──────────────────────────────────────────────────────────────────── */
/* Stock Philip Gage byte-pair encoding (as used by the disc's *.BPE files).
 * The tree is rebuilt from a run-length-compressed leaf table, then symbols
 * are walked with an explicit stack. */

int block_list_ptrs(u8 const *data, size_t size, u8 const **out, int max)
{
	int n = 0;
	size_t off = 0;
	while (size - off >= 4 && n < max) {
		u32 sz = le32(data + off) & ~3u;
		if (sz == 0 || sz > size - off - 4) {
			break;
		}
		out[n++] = data + off + 4;
		off += 4 + sz;
	}
	return n;
}

/* The growing output of bpe_decode. */
typedef struct {
	u8 *out;
	size_t len, cap;
} bpe_buf;

/* Expands the blocks from `data` into `b`; false when the stream is corrupt (the output is then unusable). */
static bool bpe_expand(u8 const *const data, size_t const size, bpe_buf *const b)
{
	size_t pos = 8;
	u8 left[256], right[256];

	for (;;) {
		if (pos >= size) {
			break;
		}
		int count = data[pos++];
		if (count < 0) {
			break;
		}
		/* Each block starts from the identity table: runs of unlisted characters stay themselves. */
		for (int k = 0; k < 256; k++) {
			left[k] = (u8)k; right[k] = 0;
		}
		int c = 0;
		for (;;) {
			if (count > 127) {
				c += count - 127;
				count = 0;
			}
			if (c >= 256) {
				break;
			}
			int i = 0;
			while (i <= count && c < 256) {
				if (pos >= size) {
					return true;
				}
				left[c] = data[pos++];
				if (c != left[c]) {
					if (pos >= size) {
						return true;
					}
					right[c] = data[pos++];
				}
				c++;
				i++;
			}
			if (c >= 256) {
				break;
			}
			if (pos >= size) {
				return true;
			}
			count = data[pos++];
		}
		if (pos >= size) {
			break;
		}
		int sz = 256 * data[pos++];
		if (pos >= size) {
			break;
		}
		sz += data[pos++];

		u8 stack[512];
		int sp = 0;
		for (;;) {
			int ch;
			if (sp > 0) {
				ch = stack[--sp];
			} else {
				if (sz <= 0) {
					break;
				}
				sz--;
				if (pos >= size) {
					break;
				}
				ch = data[pos++];
			}
			if (ch < 0) {
				break;
			}
			if (ch == left[ch]) {
				if (b->len + 1 > b->cap) {
					if (b->cap >= ((size_t)1 << 28)) {
						return false;   /* a corrupt stream must not grow without bound */
					}
					b->cap *= 2;
					u8 *const nb = bust_realloc(b->out, b->cap);
					if (!nb) {
						return false;
					}
					b->out = nb;
				}
				b->out[b->len++] = (u8)ch;
			} else {
				if (sp + 2 > (int)sizeof(stack)) {
					return false;
				}
				stack[sp++] = right[ch];
				stack[sp++] = left[ch];
			}
		}
	}
	return true;
}

u8 *bpe_decode(u8 const *const data, size_t const size, size_t *const out_size)
{
	if (size < 8 || memcmp(data, "BPE_", 4) != 0) {
		return NULL;
	}
	bpe_buf b = { .cap = 1 << 20 };
	b.out = bust_alloc(b.cap);
	if (!b.out) {
		return NULL;
	}
	if (!bpe_expand(data, size, &b)) {
		bust_free(b.out);
		return NULL;
	}
	if (out_size) {
		*out_size = b.len;
	}
	return b.out;
}

/* ── TIM ───────────────────────────────────────────────────────────────────── */

bool tim_parse(u8 const *const data, size_t const size, tim_info *const t)
{
	memset(t, 0, sizeof(*t));
	if (size < 8 || le32(data) != 0x10) {
		return false;
	}
	t->flags = le32(data + 4);
	/* The TIM flags word: bits 0..1 are the pixel mode (0 4bpp, 1 8bpp,
	 * 2 16bpp direct, 3 24bpp), bit 3 says a CLUT block is present.
	 * Bit 0 is not "16bpp": a flags-0x09 TIM is an 8bpp image with a
	 * 256-entry CLUT (the title halves, 32 TIMs on the disc). A direct TIM
	 * has no CLUT, and 128 words x 256 rows with a 256-entry palette is a
	 * 256x256 8bpp image (the title's two halves make the 512-wide screen). */
	t->pmode = (t->flags & 0x3);
	t->has_clut = (t->flags & 0x8) != 0;
	u32 o = 8;
	if (t->has_clut) {
		if (o + 12 > size) {
			return false;
		}
		t->clut_size = le32(data + o);
		t->clut_w = le16(data + o + 8);
		t->clut_h = le16(data + o + 10);
		if (o + 12 + (size_t)t->clut_w * t->clut_h * 2 > size) {
			return false;
		}
		t->clut = data + o + 12;
		o += t->clut_size;
	}
	if (o > size || size - o < 12) {
		return false;
	}
	t->image_w = le16(data + o + 8);
	t->image_h = le16(data + o + 10);
	t->pixels = data + o + 12;
	if (t->image_w == 0 || t->image_h == 0) {
		return false;
	}
	/* The image block must hold every pixel its header claims. */
	if (o + 12 + (size_t)t->image_w * t->image_h * 2 > size) {
		return false;
	}
	return true;
}

static void rgb555_to_rgba(u16 const c, u8 *const out)
{
	u32 const r = c & 0x1f, g = (c >> 5) & 0x1f, b = (c >> 10) & 0x1f, stp = (c >> 15) & 1;
	out[0] = (u8)((r << 3) | (r >> 2));
	out[1] = (u8)((g << 3) | (g >> 2));
	out[2] = (u8)((b << 3) | (b >> 2));
	bool const nonzero = (c & 0x7fff) != 0;
	out[3] = (u8)(!nonzero && !stp ? 0 : (stp ? 254 : 255));
}

/* One palette lookup; an index outside the CLUT block is transparent black. */
static void tim_pal(tim_info const *const t, u32 const row, u32 const idx, u8 *const out)
{
	u32 const e = row * t->clut_w + idx;
	if (e >= (u32)t->clut_w * t->clut_h) {
		out[0] = out[1] = out[2] = out[3] = 0; return;
	}
	rgb555_to_rgba(le16(t->clut + e * 2), out);
}

u32 tim_decode_rgba(tim_info const *const t, u32 const row, u8 *const out, u32 const max_bytes)
{
	u32 w, h;
	if (t->pmode == 0) {
		w = t->image_w * 4; h = t->image_h;
	} else if (t->pmode == 1) {
		w = t->image_w * 2; h = t->image_h;
	} else if (t->pmode == 2) {
		w = t->image_w; h = t->image_h;
	} else {
		return 0;
	}
	if (w == 0 || h == 0) {
		return 0;
	}
	u32 const need = w * h * 4;
	if (need > max_bytes) {
		return 0;
	}

	if (t->pmode == 0) {
		if (!t->has_clut || row >= t->clut_h) {
			return 0;
		}
		for (u32 y = 0; y < h; y++) {
			for (u32 x = 0; x < w; x++) {
				u32 const word_index = y * t->image_w + (x >> 2);
				u16 const word = le16(t->pixels + word_index * 2);
				u32 shift = (x & 3) * 4;
				u32 const idx = (word >> shift) & 0xf;
				tim_pal(t, row, idx, out + (y * w + x) * 4);
			}
		}
	} else if (t->pmode == 1) {
		if (!t->has_clut || row >= t->clut_h) {
			return 0;
		}
		for (u32 y = 0; y < h; y++) {
			for (u32 x = 0; x < w; x++) {
				u32 const idx = t->pixels[y * w + x];
				tim_pal(t, row, idx, out + (y * w + x) * 4);
			}
		}
	} else if (t->pmode == 2) {
		for (u32 y = 0; y < h; y++) {
			for (u32 x = 0; x < w; x++) {
				rgb555_to_rgba(le16(t->pixels + (y * w + x) * 2), out + (y * w + x) * 4);
			}
		}
	} else {
		return 0;
	}
	return need;
}

/* ── VAB / VAG ─────────────────────────────────────────────────────────────── */

bool vab_parse(u8 const *const data, size_t const size, u32 const base, vab_header *const h)
{
	if (base + 0x1a > size) {
		return false;
	}
	if (memcmp(data + base, "pBAV", 4) != 0) {
		return false;
	}
	h->nprog = le16(data + base + 0x12);
	h->nvag = le16(data + base + 0x16);
	h->tone_base = base + 32 + 128 * 16;
	h->vagtab = h->tone_base + 16 * 32 * h->nprog;
	if (h->vagtab + 512 > size) {
		return false;
	}
	return true;
}

u32 vab_vag_size(u8 const *const data, size_t const size, vab_header const *const h, u32 const vag)
{
	if (vag >= 256) {
		return 0;
	}
	if (h->vagtab + 2 * vag + 2 > size) {
		return 0;
	}
	return le16(data + h->vagtab + 2 * vag) * 8;
}

u32 vab_body_size(u8 const *const data, size_t const size, vab_header const *const h)
{
	u32 total = 0;
	for (u32 i = 0; i < 256; i++) {
		total += vab_vag_size(data, size, h, i);
	}
	return total;
}

u8 vab_center_note(u8 const *const data, size_t const size, vab_header const *const h, u32 const vag)
{
	for (u32 slot = 0; slot < (u32)h->nprog * 16; slot++) {
		u32 const a = h->tone_base + 32 * slot;
		if (a + 32 > size) {
			break;
		}
		s16 const v = le16s(data + a + 22);
		if (v >= 1 && (u32)v == vag) {
			return data[a + 4];
		}
	}
	return 72;
}

u32 vab_vag_rate(u32 const center_note)
{
	double const rate = 44100.0 * pow(2.0, ((double)(60 - (int)center_note)) / 12.0);
	return (u32)(rate + 0.5);
}

/* The SPU's ADPCM filter pairs, in 1/64 units. */
static s32 const vag_filter[5][2] = {
	{ 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 },
};

/* One block's 28 samples from its 16 bytes; `h` carries the filter's two last samples from block to block. */
static void vag_block(u8 const *const blk, s32 h[2], s16 out[VAG_BLOCK_SAMPLES])
{
	u32 shift = blk[0] & 0x0f;
	u32 const filt = (blk[0] >> 4) & 0x07;
	if (shift > 12) {
		shift = 9;   /* the SPU treats shift 13..15 as 9 */
	}
	s32 f0 = 0, f1 = 0;
	if (filt < 5) {
		f0 = vag_filter[filt][0]; f1 = vag_filter[filt][1];
	}
	s32 h1 = h[0], h2 = h[1];
	u32 n = 0;
	for (u32 i = 2; i < 16; i++) {
		u8 const byte = blk[i];
		for (int k = 0; k < 2; k++) {
			u32 const nib = (k == 0) ? (byte & 0x0f) : (byte >> 4);
			s32 s = (s32)(s16)(u16)(nib << 12) >> shift;
			s += (h1 * f0 + h2 * f1 + 32) >> 6;
			if (s > 32767) {
				s = 32767;
			}
			if (s < -32768) {
				s = -32768;
			}
			out[n++] = (s16)s;
			h2 = h1;
			h1 = s;
		}
	}
	h[0] = h1; h[1] = h2;
}

u32 vag_decode(u8 const *const src, u32 const size, s16 *const out, u32 const max_samples)
{
	return vag_decode_loop(src, size, out, max_samples, NULL);
}

u32 vag_decode_loop(u8 const *const src, u32 const size, s16 *const out, u32 const max_samples, s32 *const loop_start)
{
	u32 n = 0;
	s32 start = -1;
	bool repeat = false;
	if (loop_start) {
		*loop_start = -1;
	}
	s32 h[2] = { 0, 0 };
	for (u32 p = 0; p + 16 <= size; p += 16) {
		u8 const flag = src[p + 1];
		if (flag == 7) {
			break;
		}
		if (flag & 4) {
			start = (s32)n;
		}
		if (flag == 3) {
			repeat = true;
		}
		if (n + VAG_BLOCK_SAMPLES <= max_samples) {
			vag_block(src + p, h, out + n);
		} else {
			s16 blk[VAG_BLOCK_SAMPLES];
			vag_block(src + p, h, blk);
			if (n < max_samples) {
				memcpy(out + n, blk, (size_t)(max_samples - n) * sizeof(s16));
			}
		}
		n += VAG_BLOCK_SAMPLES;
	}
	if (loop_start) {
		*loop_start = (repeat && start >= 0 && (u32)start < n) ? start : (repeat ? 0 : -1);
	}
	return n < max_samples ? n : max_samples;
}

void vag_stream_open(vag_stream *const st, u8 const *const src, u32 const size)
{
	memset(st, 0, sizeof(*st));
	st->src = src;
	st->size = size;
}

bool vag_stream_next(vag_stream *const st, s16 *const out)
{
	if (st->i == st->n) {
		if (st->at + 16 > st->size || st->src[st->at + 1] == 7) {
			return false;
		}
		vag_block(st->src + st->at, st->h, st->blk);
		st->at += 16;
		st->i = 0;
		st->n = VAG_BLOCK_SAMPLES;
	}
	*out = st->blk[st->i++];
	return true;
}

/* vag_decode_loop's count and loop start without the samples: they follow from the blocks' flags alone (28 samples a
 * block up to the end flag, the loop from the block flagged as its start). */
u32 vag_measure(u8 const *const src, u32 const size, s32 *const loop_start)
{
	u32 n = 0;
	s32 start = -1;
	bool repeat = false;
	for (u32 p = 0; p + 16 <= size; p += 16) {
		u8 const flag = src[p + 1];
		if (flag == 7) {
			break;
		}
		if (flag & 4) {
			start = (s32)n;
		}
		if (flag == 3) {
			repeat = true;
		}
		n += 28;
	}
	if (loop_start) {
		*loop_start = (repeat && start >= 0 && (u32)start < n) ? start : (repeat ? 0 : -1);
	}
	return n;
}

/* ── SEDT ──────────────────────────────────────────────────────────────────── */

bool sedt_open(sedt_archive *const a, u8 const *const data, size_t const size)
{
	memset(a, 0, sizeof(*a));
	if (size < 8 || memcmp(data, "SEDT", 4) != 0) {
		return false;
	}
	u32 const count = le32(data + 4);
	if (count > (size - 8) / 4) {
		return false;
	}
	a->data = data;
	a->size = size;
	a->count = count;
	a->subs = bust_calloc(count ? count : 1, sizeof(sedt_sub));
	for (u32 i = 0; i < count; i++) {
		u32 const o = le32(data + 8 + 4 * i);
		u32 const e = (i + 1 < count) ? le32(data + 8 + 4 * (i + 1)) : (u32)size;
		if (o > e || e > size) {
			sedt_close(a); return false;
		}
		a->subs[i].off = o;
		a->subs[i].size = e - o;
	}
	return true;
}

void sedt_close(sedt_archive *const a)
{
	if (!a) {
		return;
	}
	bust_free(a->subs);
	a->subs = NULL;
	a->count = 0;
}

u32 sedt_pair_vabs(sedt_archive const *const a, u32 *const heads, u32 *const bodies, u32 const max_pairs)
{
	u32 np = 0;
	/* A body pairs with one header only (the extractor pops the body it took): banks of
	 * equal size would otherwise all take the first. */
	bool used[256] = { false };
	for (u32 i = 0; i < a->count; i++) {
		u8 const *const p = a->data + a->subs[i].off;
		if (a->subs[i].size < 4 || memcmp(p, "pBAV", 4) != 0) {
			continue;
		}
		vab_header h;
		if (!vab_parse(a->data, a->size, a->subs[i].off, &h)) {
			continue;
		}
		u32 const want = vab_body_size(a->data, a->size, &h);
		for (u32 j = 0; j < a->count; j++) {
			if (j == i || (j < 256 && used[j])) {
				continue;
			}
			u8 const *const q = a->data + a->subs[j].off;
			if (a->subs[j].size >= 4 && memcmp(q, "pBAV", 4) == 0) {
				continue;
			}
			if (a->subs[j].size == want) {
				if (np < max_pairs) {
					heads[np] = i; bodies[np] = j;
				}
				if (j < 256) {
					used[j] = true;
				}
				np++;
				break;
			}
		}
	}
	return np;
}
