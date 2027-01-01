/* png.c — see png.h. */
#include "png.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "crc32.h"
#include "deflate.h"
#include "inflate.h"

static void put_be32(u8 *const p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static int paeth(int const a, int const b, int const c)
{
	int const p = a + b - c;
	int const pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
	return (pa <= pb && pa <= pc) ? a : (pb <= pc) ? b : c;
}

/* The decode proper; the IDAT bytes it collects go to `*idat`, which the caller frees. */
static bool png_decode_work(u8 const *const data, size_t const n, bust_image *const out, u8 **const idat)
{
	static u8 const sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
	if (n < 8 || memcmp(data, sig, 8) != 0) {
		return false;
	}
	size_t pos = 8;
	u32 w = 0, h = 0;
	int channels = 0;
	size_t idat_len = 0;
	bool seen_ihdr = false, seen_iend = false;
	while (n - pos >= 12) {
		u32 len = be32(data + pos);
		u8 const *const type = data + pos + 4;
		if ((size_t)len > n - pos - 12) {
			return false;
		}
		u8 const *const body = data + pos + 8;
		if (bust_crc32(0, type, 4 + (size_t)len) != be32(body + len)) {
			return false;
		}
		if (!memcmp(type, "IHDR", 4)) {
			if (len != 13 || seen_ihdr || pos != 8) {   /* one, in front: a caller may have read the size there (app/cheevos_badge.c) */
				return false;
			}
			w = be32(body); h = be32(body + 4);
			int const depth = body[8], color = body[9];
			if (depth != 8 || body[12] != 0 || body[10] != 0 || body[11] != 0) {
				return false;
			}
			channels = color == 0 ? 1 : color == 2 ? 3 : color == 6 ? 4 : 0;
			if (!channels || !w || !h || w > 65536 || h > 65536) {
				return false;
			}
			seen_ihdr = true;
		} else if (!memcmp(type, "IDAT", 4)) {
			u8 *const nb = bust_realloc(*idat, idat_len + len);
			if (!nb) {
				return false;
			}
			*idat = nb;
			memcpy(*idat + idat_len, body, len);
			idat_len += len;
		} else if (!memcmp(type, "IEND", 4)) {
			seen_iend = true;
			break;
		} else if (!(type[0] & 0x20)) {
			return false;   /* an unknown critical chunk */
		}
		pos += 12 + (size_t)len;
	}
	if (!seen_ihdr || !seen_iend || !*idat) {
		return false;
	}

	size_t stride = (size_t)w * (size_t)channels;
	/* w, h <= 65536, yet on a 32-bit size_t the products can still wrap */
	if (stride > SIZE_MAX / 4 || (size_t)h > SIZE_MAX / (stride + 1)) {
		return false;
	}
	size_t raw_len = (stride + 1) * h;
	u8 *raw = bust_alloc(raw_len);
	if (!raw) {
		return false;
	}
	size_t got = 0;
	if (!bust_zlib_decompress(*idat, idat_len, raw, raw_len, &got) || got != raw_len) {
		bust_free(raw); return false;
	}
	bust_free(*idat);
	*idat = NULL;

	u8 *const pix = bust_alloc(stride * h);
	if (!pix) {
		bust_free(raw); return false;
	}
	int const bpp = channels;
	for (u32 y = 0; y < h; y++) {
		u8 const *src = raw + (size_t)y * (stride + 1);
		u8 *const row = pix + (size_t)y * stride;
		u8 const *const up = y ? row - stride : NULL;
		int const filter = src[0];
		src++;
		for (size_t x = 0; x < stride; x++) {
			int const a = x >= (size_t)bpp ? row[x - bpp] : 0;
			int const b = up ? up[x] : 0;
			int c = (up && x >= (size_t)bpp) ? up[x - bpp] : 0;
			int v = src[x];
			switch (filter) {
			case 0: break;
			case 1: v += a; break;
			case 2: v += b; break;
			case 3: v += (a + b) >> 1; break;
			case 4: v += paeth(a, b, c); break;
			default: bust_free(raw); bust_free(pix); return false;
			}
			row[x] = (u8)v;
		}
	}
	bust_free(raw);
	out->width = w; out->height = h; out->channels = channels; out->pixels = pix;
	return true;
}

bool bust_png_decode(u8 const *const data, size_t const n, bust_image *const out)
{
	memset(out, 0, sizeof(*out));
	u8 *idat = NULL;
	bool const ok = png_decode_work(data, n, out, &idat);
	bust_free(idat);
	return ok;
}

static void put_chunk(u8 **buf, size_t *len, size_t *cap, char const *const type, u8 const *const body, u32 const blen)
{
	if (*len + 12 + blen > *cap) {
		size_t c = *cap ? *cap : 1024;
		while (c < *len + 12 + blen) {
			c *= 2;
		}
		u8 *const nb = bust_realloc(*buf, c);
		if (!nb) {
			*buf = NULL; return;
		}
		*buf = nb; *cap = c;
	}
	u8 *const p = *buf + *len;
	put_be32(p, blen);
	memcpy(p + 4, type, 4);
	if (blen) {
		memcpy(p + 8, body, blen);
	}
	put_be32(p + 8 + blen, bust_crc32(0, p + 4, 4 + (size_t)blen));
	*len += 12 + blen;
}

u8 *bust_png_encode(u8 const *const pixels, u32 const width, u32 height, int const channels, size_t *const out_len)
{
	if (!width || !height || (channels != 1 && channels != 3 && channels != 4)) {
		return NULL;
	}
	size_t stride = (size_t)width * (size_t)channels;
	if ((size_t)height > SIZE_MAX / (stride + 1)) {
		return NULL;
	}
	u8 *raw = bust_alloc((stride + 1) * height);
	u8 *const trial = bust_alloc(stride);
	if (!raw || !trial) {
		bust_free(raw); bust_free(trial); return NULL;
	}
	int const bpp = channels;
	for (u32 y = 0; y < height; y++) {
		u8 const *const row = pixels + (size_t)y * stride;
		u8 const *const up = y ? row - stride : NULL;
		u8 *const dst = raw + (size_t)y * (stride + 1);
		int best = 0;
		u64 best_cost = ~0uLL;
		for (int f = 0; f < 5; f++) {
			u64 cost = 0;
			for (size_t x = 0; x < stride; x++) {
				int const a = x >= (size_t)bpp ? row[x - bpp] : 0;
				int const b = up ? up[x] : 0;
				int const c = (up && x >= (size_t)bpp) ? up[x - bpp] : 0;
				int const pred = f == 0 ? 0 : f == 1 ? a : f == 2 ? b : f == 3 ? (a + b) >> 1 : paeth(a, b, c);
				int const d = (u8)(row[x] - pred);
				trial[x] = (u8)d;
				cost += (u64)(d < 128 ? d : 256 - d);
			}
			if (cost < best_cost) {
				best_cost = cost; best = f; memcpy(dst + 1, trial, stride);
			}
		}
		dst[0] = (u8)best;
	}
	bust_free(trial);
	size_t zlen = 0;
	u8 *z = bust_zlib_compress(raw, (stride + 1) * height, &zlen);
	bust_free(raw);
	if (!z) {
		return NULL;
	}

	u8 *buf = NULL; size_t len = 0, cap = 0;
	static u8 const sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
	buf = bust_alloc(1024); cap = 1024;
	if (!buf) {
		bust_free(z); return NULL;
	}
	memcpy(buf, sig, 8); len = 8;
	u8 ihdr[13];
	put_be32(ihdr, width); put_be32(ihdr + 4, height);
	ihdr[8] = 8; ihdr[9] = channels == 1 ? 0 : channels == 3 ? 2 : 6;
	ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
	put_chunk(&buf, &len, &cap, "IHDR", ihdr, 13);
	if (buf) {
		put_chunk(&buf, &len, &cap, "IDAT", z, (u32)zlen);
	}
	if (buf) {
		put_chunk(&buf, &len, &cap, "IEND", NULL, 0);
	}
	bust_free(z);
	if (!buf) {
		return NULL;
	}
	*out_len = len;
	return buf;
}
