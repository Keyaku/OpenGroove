/* xcheck.c — a command-line driver for the pack library's codecs, used by
 * xcheck.py to compare them with zlib, PIL and ffmpeg.
 *
 *   xcheck zlib IN OUT              compress IN (zlib stream)
 *   xcheck unzlib IN OUT CAP        decompress
 *   xcheck pngenc IN OUT W H C      encode raw pixels (C = 1, 3 or 4)
 *   xcheck pngdec IN OUT            decode, print "W H C", write raw pixels
 *   xcheck flacenc IN OUT CH RATE   encode raw s16le
 *   xcheck flacdec IN OUT           decode, write raw s16le
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/pack/deflate.h"
#include "../../src/pack/flac.h"
#include "../../src/pack/inflate.h"
#include "../../src/pack/png.h"

static u8 *slurp(char const *p, size_t *n)
{
	FILE *const f = fopen(p, "rb");
	if (!f) {
		return NULL;
	}
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f); return NULL;
	}
	long const len = ftell(f);
	if (len < 0 || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f); return NULL;
	}
	*n = (size_t)len;
	u8 *const b = malloc(*n ? *n : 1);
	if (!b || fread(b, 1, *n, f) != *n) {
		free(b); fclose(f); return NULL;
	}
	fclose(f);
	return b;
}

static bool dump(char const *p, u8 const *const b, size_t n)
{
	FILE *const f = fopen(p, "wb");
	if (!f) {
		return false;
	}
	bool const ok = (n == 0 || fwrite(b, 1, n, f) == n);
	return fclose(f) == 0 && ok;
}

#define NEED(k) do { if (argc < (k)) { fprintf(stderr, "xcheck %s: needs %d arguments\n", cmd, (k) - 1); return 2; } } while (0)

int main(int const argc, char **argv)
{
	if (argc < 4) {
		fprintf(stderr, "usage: xcheck CMD IN OUT [args...] (see the header of xcheck.c)\n"); return 2;
	}
	char const *const cmd = argv[1];
	size_t n = 0;
	u8 const *in = slurp(argv[2], &n);
	if (!in) {
		fprintf(stderr, "cannot read %s\n", argv[2]); return 1;
	}
	if (!strcmp(cmd, "zlib")) {
		size_t o = 0;
		u8 const *z = bust_zlib_compress(in, n, &o);
		if (!z) {
			fprintf(stderr, "deflate FAILED\n"); return 1;
		}
		return dump(argv[3], z, o) ? 0 : 1;
	}
	if (!strcmp(cmd, "unzlib")) {
		NEED(5);
		size_t cap = (size_t)strtoull(argv[4], NULL, 10), o = 0;
		u8 *d = malloc(cap ? cap : 1);
		if (!d || !bust_zlib_decompress(in, n, d, cap, &o)) {
			fprintf(stderr, "inflate FAILED\n"); return 1;
		}
		return dump(argv[3], d, o) ? 0 : 1;
	}
	if (!strcmp(cmd, "pngenc")) {
		NEED(7);
		int w = atoi(argv[4]), h = atoi(argv[5]), c = atoi(argv[6]);
		if (w <= 0 || h <= 0 || (c != 1 && c != 3 && c != 4) || n < (size_t)w * h * c) {
			fprintf(stderr, "bad pngenc arguments\n"); return 2;
		}
		size_t o = 0;
		u8 const *p = bust_png_encode(in, (u32)w, (u32)h, c, &o);
		if (!p) {
			fprintf(stderr, "png encode FAILED\n"); return 1;
		}
		return dump(argv[3], p, o) ? 0 : 1;
	}
	if (!strcmp(cmd, "pngdec")) {
		bust_image im;
		if (!bust_png_decode(in, n, &im)) {
			fprintf(stderr, "png decode FAILED\n"); return 1;
		}
		printf("%u %u %d\n", im.width, im.height, im.channels);
		return dump(argv[3], im.pixels, (size_t)im.width * im.height * im.channels) ? 0 : 1;
	}
	if (!strcmp(cmd, "flacenc")) {
		NEED(6);
		int ch = atoi(argv[4]);
		u32 rate = (u32)strtoul(argv[5], NULL, 10);
		if (ch < 1 || ch > 8) {
			fprintf(stderr, "bad channel count\n"); return 2;
		}
		/* the input is s16le bytes: convert with the engine's accessors, not a pointer cast */
		size_t frames = n / (2 * (size_t)ch), count = frames * ch;
		s16 *pcm = malloc(count ? count * sizeof(s16) : 1);
		if (!pcm) {
			return 1;
		}
		for (size_t i = 0; i < count; i++) {
			pcm[i] = rds16(in + 2 * i);
		}
		size_t o = 0;
		u8 const *p = bust_flac_encode(pcm, (u32)frames, ch, rate, &o);
		if (!p) {
			fprintf(stderr, "flac encode FAILED\n"); return 1;
		}
		if (!dump(argv[3], p, o)) {
			return 1;
		}
		printf("%zu -> %zu\n", n, o);
		return 0;
	}
	if (!strcmp(cmd, "flacdec")) {
		bust_flac_audio a;
		if (!bust_flac_decode(in, n, &a)) {
			fprintf(stderr, "flac decode FAILED\n"); return 1;
		}
		printf("%u frames %d ch %u Hz\n", a.frames, a.channels, a.rate);
		size_t const count = (size_t)a.frames * a.channels;
		u8 *const bytes = malloc(count ? count * 2 : 1);
		if (!bytes) {
			return 1;
		}
		for (size_t i = 0; i < count; i++) {
			wr16(bytes + 2 * i, (u16)a.pcm[i]);
		}
		return dump(argv[3], bytes, count * 2) ? 0 : 1;
	}
	fprintf(stderr, "unknown command %s\n", cmd);
	return 2;
}
