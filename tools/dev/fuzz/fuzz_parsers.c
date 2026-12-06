/* fuzz_parsers.c — a libFuzzer target over the readers of the files a mod brings (PNG, JPEG, FLAC, DEFLATE, bdat, glTF,
 * fonts, ZIP), one reader a build: FUZZ_TARGET names it. Built and run by fuzz.sh. */
#include <stdio.h>
#include <string.h>

#include <unistd.h>

#include "src/format/font.h"
#include "src/format/gltf.h"
#include "src/pack/flac.h"
#include "src/pack/inflate.h"
#include "src/pack/jpeg.h"
#include "src/pack/png.h"
#include "src/pack/zip.h"
#include "src/script/bdat.h"
#include "src/util/bust_a_groove.h"

enum { PNG = 1, JPEG, FLAC, DEFLATE, BDAT, GLTF, FONT, ZIP };

static bool put_none(void *const user, char const *const name, u8 const *const data, size_t const n)
{
	(void)user; (void)name; (void)data; (void)n;
	return true;
}

static void font(u8 const *const d, size_t const n)
{
	char err[200];
	bust_font *const f = bust_font_open(d, n, err, sizeof err);
	if (!f) {
		return;
	}
	for (u32 c = 32; c < 128; c++) {
		int const g = bust_font_glyph(f, c);
		bust_font_bitmap b;
		if (bust_font_render(f, g, 16.0f, 0.0f, &b)) {
			bust_font_bitmap_free(&b);
		}
		bust_font_kerning(f, g, g);
	}
	bust_font_close(f);
}

/* bust_zip_read takes a path: the input goes to a file in /dev/shm first */
static void zip(u8 const *const d, size_t const n)
{
	static char path[64];
	if (!path[0]) {
		snprintf(path, sizeof path, "/dev/shm/fuzz-parsers-%d.zip", (int)getpid());
	}
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	fwrite(d, 1, n, f);
	fclose(f);
	char top[256], err[256];
	bust_zip_read(path, put_none, NULL, top, sizeof top, err, sizeof err);
	remove(path);
}

int LLVMFuzzerTestOneInput(u8 const *const d, size_t const n)
{
	char err[200];
	bust_image im = { 0 };
	switch (FUZZ_TARGET) {
	case PNG:
		if (bust_png_decode(d, n, &im)) {
			bust_free(im.pixels);
		}
		break;
	case JPEG:
		if (bust_jpeg_decode(d, n, &im)) {
			bust_free(im.pixels);
		}
		break;
	case FLAC: {
		bust_flac_audio a = { 0 };
		if (bust_flac_decode(d, n, &a)) {
			bust_free(a.pcm);
		}
		break;
	}
	case DEFLATE: {
		static u8 out[1 << 20];
		size_t len = 0, used = 0;
		bust_inflate(d, n, out, sizeof out, &len, &used);
		break;
	}
	case BDAT:
		bdat_free(bdat_parse((char const *)d, n, "fuzz", err, sizeof err));
		break;
	case GLTF: {
		bust_gltf g;
		memset(&g, 0, sizeof g);
		bust_gltf_read(&g, d, n, err, sizeof err);
		bust_gltf_free(&g);
		break;
	}
	case FONT: font(d, n); break;
	case ZIP: zip(d, n); break;
	default: break;
	}
	return 0;
}
