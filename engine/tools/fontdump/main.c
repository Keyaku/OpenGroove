/* fontdump — a line of text drawn by the engine's font reader (src/format/font.h) into a greyscale PNG, for checking a font
 * by eye (.claude/docs/engine/FONTS.md "The reader"). Lines are split at "\n"; each glyph is placed at its sub-pixel pen position,
 * advanced by its advance width and the kern table's pair.
 *
 *   build/fontdump FONT PX_PER_EM TEXT OUT.png
 *   build/fontdump FONT PX_PER_EM TEXT -        one line per character: code point, glyph, w, h, left, top, coverage sum / 255
 *   build/fontdump FONT PX_PER_EM TEXT -k       one line per adjacent pair: the two code points and their kerning in font units
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/format/font.h"
#include "../../src/pack/png.h"

/* The next code point of a UTF-8 string (a malformed byte stands for itself). */
static u32 next_utf8(char const **const s)
{
	u8 const *const p = (u8 const *)*s;
	u32 c = p[0];
	int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
	if (n) {
		c &= 0x3fu >> n;
	}
	int i = 1;
	for (; i <= n && (p[i] & 0xc0) == 0x80; i++) {
		c = (c << 6) | (p[i] & 0x3f);
	}
	if (i <= n) {
		c = p[0]; i = 1;
	}
	*s += i;
	return c;
}

int main(int const argc, char **const argv)
{
	if (argc != 5) {
		fprintf(stderr, "usage: %s FONT PX_PER_EM TEXT OUT.png\n", argv[0]); return 2;
	}
	char err[128];
	bust_font *f = bust_font_load(argv[1], err, sizeof err);
	if (!f) {
		fprintf(stderr, "%s: %s\n", argv[1], err); return 1;
	}
	f32 const px = (f32)atof(argv[2]);
	if (!strcmp(argv[4], "-k")) {
		u32 prev = 0;
		for (char const *t = argv[3]; *t;) {
			u32 const cp = next_utf8(&t);
			if (prev) {
				printf("%u %u %d\n", prev, cp, bust_font_kerning(f, bust_font_glyph(f, prev), bust_font_glyph(f, cp)));
			}
			prev = cp;
		}
		bust_font_close(f);
		return 0;
	}
	if (!strcmp(argv[4], "-")) {
		for (char const *t = argv[3]; *t;) {
			u32 const cp = next_utf8(&t);
			int const g = bust_font_glyph(f, cp);
			bust_font_bitmap b;
			double sum = 0;
			if (!bust_font_render(f, g, px, 0, &b)) {
				printf("%u %d -\n", cp, g); continue;
			}
			for (int i = 0; i < b.w * b.h; i++) {
				sum += b.pixels[i];
			}
			printf("%u %d %d %d %d %d %.2f\n", cp, g, b.w, b.h, b.left, b.top, sum / 255.0);
			bust_font_bitmap_free(&b);
		}
		bust_font_close(f);
		return 0;
	}
	bust_font_metrics const m = bust_font_get_metrics(f);
	f32 const s = px / (f32)m.units_per_em;
	int const line_h = (int)ceilf((f32)(m.ascender - m.descender + m.line_gap) * s);
	/* measure: the widest line, the number of lines */
	int lines = 1, width = 0;
	{
		f32 pen = 0;
		int prev = 0;
		for (char const *t = argv[3]; *t;) {
			if (*t == '\n') {
				t++; lines++; pen = 0; prev = 0; continue;
			}
			int const g = bust_font_glyph(f, next_utf8(&t));
			if (prev) {
				pen += (f32)bust_font_kerning(f, prev, g) * s;
			}
			pen += (f32)bust_font_advance(f, g) * s;
			prev = g;
			if ((int)ceilf(pen) > width) {
				width = (int)ceilf(pen);
			}
		}
	}
	int const W = width + 16, H = lines * line_h + 16;
	u8 *img = calloc((size_t)W * (size_t)H, 1);
	if (!img) {
		return 1;
	}
	f32 pen = 8;
	int prev = 0, line = 0, missing = 0;
	for (char const *t = argv[3]; *t;) {
		if (*t == '\n') {
			t++; line++; pen = 8; prev = 0; continue;
		}
		u32 const cp = next_utf8(&t);
		int const g = bust_font_glyph(f, cp);
		if (!g && cp != ' ') {
			missing++;
		}
		if (prev) {
			pen += (f32)bust_font_kerning(f, prev, g) * s;
		}
		int const base = 8 + line * line_h + (int)ceilf((f32)m.ascender * s);
		bust_font_bitmap b;
		f32 const whole = floorf(pen);
		if (bust_font_render(f, g, px, pen - whole, &b)) {
			for (int y = 0; y < b.h; y++) {
				for (int x = 0; x < b.w; x++) {
					int const X = (int)whole + b.left + x, Y = base + b.top + y;
					if (X < 0 || Y < 0 || X >= W || Y >= H) {
						continue;
					}
					int const v = img[(size_t)Y * W + X] + b.pixels[(size_t)y * b.w + x];
					img[(size_t)Y * W + X] = (u8)(v > 255 ? 255 : v);
				}
			}
			bust_font_bitmap_free(&b);
		}
		pen += (f32)bust_font_advance(f, g) * s;
		prev = g;
	}
	size_t n = 0;
	u8 *png = bust_png_encode(img, (u32)W, (u32)H, 1, &n);
	FILE *const o = png ? fopen(argv[4], "wb") : NULL;
	if (o) {
		fwrite(png, 1, n, o); fclose(o);
	}
	printf("%s: %d x %d, %d characters without a glyph\n", argv[4], W, H, missing);
	free(png);
	free(img);
	bust_font_close(f);
	return o ? 0 : 1;
}
