/* upscaledump — a texture dumped by BUST_TEX_DUMP (src/gfx/gfx.c tex_dump) through TEXTURE UPSCALING's scaler, for looking
 * at what it makes of the game's own textures outside a round (tools/dev/upscale_sheet.py draws the planes).
 *
 *   build/upscaledump IN.btx ROWS METHOD SCALE OUT
 *
 * ROWS: the texture's .rows file (the palette rows each cell was drawn with), or - for none. METHOD: upscale.h's number.
 * OUT: the scaled plane, (w * SCALE) x (h * SCALE) bytes. Prints the scaling's time (the best of five).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../src/gfx/upscale.h"

static u8 *file_read(char const *const path, size_t *const size)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long const n = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8 *const d = n > 0 ? malloc((size_t)n) : NULL;
	if (d && fread(d, 1, (size_t)n, f) != (size_t)n) {
		free(d);
		fclose(f);
		return NULL;
	}
	fclose(f);
	*size = d ? (size_t)n : 0;
	return d;
}

int main(int const argc, char **const argv)
{
	if (argc != 6) {
		fprintf(stderr, "usage: %s IN.btx ROWS|- METHOD SCALE OUT\n", argv[0]);
		return 2;
	}
	size_t size = 0;
	u8 *const d = file_read(argv[1], &size);
	if (!d || size < 20 || memcmp(d, "BTX1", 4)) {
		fprintf(stderr, "%s: not a texture dump\n", argv[1]);
		return 1;
	}
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = rd32(d + 4);
	t.h = rd32(d + 8);
	t.clut_count = rd32(d + 12);
	t.scene = (u8)rd32(d + 16);
	size_t const texels = (size_t)t.w * t.h, entries = (size_t)t.clut_count * 256;
	if (size < 20 + texels + entries * 2) {
		fprintf(stderr, "%s: cut short\n", argv[1]);
		return 1;
	}
	t.index = d + 20;
	t.clut = malloc(entries * sizeof(u16));
	for (size_t i = 0; i < entries; i++) {
		t.clut[i] = rd16(d + 20 + texels + i * 2);
	}
	size_t const cells = (size_t)((t.w + 3) / 4) * ((t.h + 3) / 4);
	if (strcmp(argv[2], "-")) {
		size_t rsize = 0;
		u8 *const rows = file_read(argv[2], &rsize);
		if (!rows || rsize != cells * 4) {
			fprintf(stderr, "%s: not this texture's rows\n", argv[2]);
			return 1;
		}
		t.row_cells = malloc(cells * sizeof(u32));
		for (size_t i = 0; i < cells; i++) {
			t.row_cells[i] = rd32(rows + i * 4);
		}
		free(rows);
	}
	int const method = atoi(argv[3]), s = atoi(argv[4]);
	t.classed = true;
	u8 *out = NULL;
	double best = 0.0;
	for (int k = 0; k < 5; k++) {
		struct timespec t0, t1;
		clock_gettime(CLOCK_MONOTONIC, &t0);   /* as gfx.c reads it: timespec_get is not in every platform's C library */
		u8 *const plane = bust_upscale_plane(&t, method, s);
		clock_gettime(CLOCK_MONOTONIC, &t1);
		double const ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
		best = k == 0 || ms < best ? ms : best;
		bust_free(out);
		out = plane;
	}
	printf("%.2f ms\n", best);
	if (!out) {
		fprintf(stderr, "%s: not scaled\n", argv[1]);
		return 1;
	}
	FILE *const f = fopen(argv[5], "wb");
	if (!f || fwrite(out, 1, texels * (size_t)s * (size_t)s, f) != texels * (size_t)s * (size_t)s) {
		fprintf(stderr, "%s: not written\n", argv[5]);
		return 1;
	}
	fclose(f);
	return 0;
}
