/* labeldump — writes the disc's text-bearing sheets as greyscale PNGs for OCR (.claude/docs/engine/LANGUAGES.md): every texture entry
 * of the archives named, once per CLUT row (at most `rows`), scaled 3x. The output is game art: it goes under proprietary/.
 *
 *   labeldump DISC OUT_DIR ROWS ARCHIVE [ARCHIVE ...]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/format/assets.h"
#include "../../src/format/texture.h"
#include "../../src/pack/png.h"

enum { SCALE = 3 };

int main(int const argc, char **const argv)
{
	if (argc < 5) {
		fprintf(stderr, "usage: labeldump DISC OUT_DIR ROWS ARCHIVE [ARCHIVE ...]\n"); return 2;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a) {
		fprintf(stderr, "labeldump: cannot open %s\n", argv[1]); return 1;
	}
	int const rows = atoi(argv[3]);
	for (int k = 4; k < argc; k++) {
		bust_archive *const ar = bust_assets_archive(a, argv[k]);
		if (!ar) {
			fprintf(stderr, "labeldump: no %s\n", argv[k]); continue;
		}
		char flat[96];
		snprintf(flat, sizeof flat, "%s", argv[k]);
		for (char *p = flat; *p; p++) {
			if (*p == '/' || *p == '.') {
				*p = '_';
			}
		}
		for (u32 e = 0; e < bust_archive_count(ar); e++) {
			bust_texture t;
			if (bust_archive_kind(ar, e) != BUST_ENTRY_TEXTURE || !bust_archive_texture(ar, e, &t)) {
				continue;
			}
			u32 const nrows = t.direct ? 1 : t.clut_count < (u32)rows ? t.clut_count : (u32)rows;
			for (u32 row = 0; row < nrows; row++) {
				u32 const W = t.w * SCALE, H = t.h * SCALE;
				u8 *px = malloc((size_t)W * H);
				if (!px) {
					return 1;
				}
				for (u32 y = 0; y < t.h; y++) {
					for (u32 x = 0; x < t.w; x++) {
						int r, g, b;
						if (t.direct) {
							u8 const *const c = t.rgba + ((size_t)y * t.w + x) * 4; r = c[0]; g = c[1]; b = c[2];
						} else {
							u16 const c = t.clut[row * 256 + t.index[(size_t)y * t.w + x]];
							r = (c & 31) << 3; g = ((c >> 5) & 31) << 3; b = ((c >> 10) & 31) << 3;
						}
						u8 const l = (u8)((r * 77 + g * 150 + b * 29) >> 8);
						for (u32 sy = 0; sy < SCALE; sy++) {
							memset(px + ((size_t)(y * SCALE + sy)) * W + x * SCALE, l, SCALE);
						}
					}
				}
				size_t n = 0;
				u8 *png = bust_png_encode(px, W, H, 1, &n);
				char path[1200];
				snprintf(path, sizeof path, "%s/%s_%03u_r%u.png", argv[2], flat, e, row);
				FILE *const f = png ? fopen(path, "wb") : NULL;
				if (f) {
					fwrite(png, 1, n, f); fclose(f); printf("%s %ux%u\n", path, t.w, t.h);
				}
				free(png);
				free(px);
			}
			bust_texture_free(&t);
		}
	}
	bust_assets_close(a);
	return 0;
}
