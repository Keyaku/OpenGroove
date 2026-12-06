/* test_jpeg.c — the JPEG decoder (src/pack/jpeg.h) against libjpeg's own decode (through PIL) of streams libjpeg made:
 * baseline and progressive, 4:4:4, 4:2:2 and 4:2:0, grayscale, restart intervals, odd sizes (tests/gen_jpeg_vectors.py).
 * Every sample within 3 of libjpeg's (its integer IDCT and colour tables against the float ones here; the subsampled
 * chroma smoothed the same way). Then the refusals. No disc needed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/pack/jpeg.h"
#include "jpeg_vectors.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	printf("test: libjpeg's streams\n");
	for (size_t i = 0; i < sizeof jpeg_cases / sizeof jpeg_cases[0]; i++) {
		bust_image im;
		bool const ok = bust_jpeg_decode(jpeg_cases[i].jpg, jpeg_cases[i].size, &im);
		CHECK(ok, "%s decodes", jpeg_cases[i].name);
		if (!ok) {
			continue;
		}
		CHECK(im.width == JPEG_VEC_W && im.height == JPEG_VEC_H && im.channels == jpeg_cases[i].channels, "%s: %ux%u x%d", jpeg_cases[i].name,
			im.width, im.height, im.channels);
		size_t const n = (size_t)JPEG_VEC_W * JPEG_VEC_H * (size_t)jpeg_cases[i].channels;
		int worst = 0;
		double sum = 0;
		for (size_t k = 0; k < n && im.width == JPEG_VEC_W; k++) {
			int const d = abs((int)im.pixels[k] - (int)jpeg_cases[i].ref[k]);
			if (d > worst) {
				worst = d;
			}
			sum += d;
		}
		double const mean = sum / (double)n;
		printf("  %-12s against libjpeg: worst %3d, mean %.2f\n", jpeg_cases[i].name, worst, mean);
		CHECK(worst <= 3, "%s: a sample %d from libjpeg's", jpeg_cases[i].name, worst);
		bust_free(im.pixels);
	}
	printf("test: what it refuses\n");
	bust_image im;
	CHECK(!bust_jpeg_decode((u8 const *)"\x89PNG", 4, &im), "not a JPEG");
	CHECK(!bust_jpeg_decode(jpeg_cases[0].jpg, 200, &im) || im.pixels, "a truncated stream fails or decodes what it has");
	if (im.pixels) {
		bust_free(im.pixels);
	}
	u8 *const arith = malloc(jpeg_cases[0].size);
	memcpy(arith, jpeg_cases[0].jpg, jpeg_cases[0].size);
	for (unsigned k = 2; k + 1 < jpeg_cases[0].size; k++) {
		if (arith[k] == 0xff && arith[k + 1] == 0xc0) {
			arith[k + 1] = 0xc9; break;
		}
	}
	CHECK(!bust_jpeg_decode(arith, jpeg_cases[0].size, &im), "an arithmetic-coded frame");
	free(arith);
	CHECK(bust_image_decode(jpeg_cases[0].jpg, jpeg_cases[0].size, &im) && im.channels == 3, "bust_image_decode tells a JPEG by its signature");
	if (im.pixels) {
		bust_free(im.pixels);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
