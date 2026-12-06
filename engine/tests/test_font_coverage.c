/* test_font_coverage.c — the open fallback fonts (.claude/docs/engine/FONTS.md) against every character the engine's own text can
 * draw without the disc: the five languages' translations (scripts/lang/<l>.txt), the engine's words (data/text.bdat) and
 * the label table (data/labels.bdat). Chango and Rubik Mono One draw the menus, banners and messages in every language and
 * must hold each character; Press Start 2P draws the system text and the credits (English): its gaps are listed, not failed.
 * Skips when the fonts were not fetched (build/fonts, tools/fetch_fonts.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/font.h"

static int failures;

static u32 seen[0x3000 / 32];   /* the codepoints used, below U+3000 */

static void scan(char const *const path)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		printf("FAIL: cannot read %s\n", path); failures++; return;
	}
	int c;
	while ((c = fgetc(f)) != EOF) {
		u32 cp = (u32)c;
		int more = 0;
		if (c >= 0xf0) {
			cp = (u32)c & 7; more = 3;
		} else if (c >= 0xe0) {
			cp = (u32)c & 15; more = 2;
		} else if (c >= 0xc0) {
			cp = (u32)c & 31; more = 1;
		}
		for (int k = 0; k < more; k++) {
			int const d = fgetc(f);
			if (d == EOF) {
				break;
			}
			cp = (cp << 6) | ((u32)d & 63);
		}
		if (cp >= 0x20 && cp < 0x3000) {
			seen[cp / 32] |= 1u << (cp % 32);
		}
	}
	fclose(f);
}

int main(void)
{
	static char const *const files[] = { "scripts/lang/f.txt", "scripts/lang/g.txt", "scripts/lang/i.txt", "scripts/lang/s.txt",
		"scripts/data/text.bdat", "scripts/data/labels.bdat" };
	for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
		scan(files[i]);
	}
	static struct { char const *file; bool must; } const fonts[] = {
		{ "build/fonts/Chango-Regular.ttf", true }, { "build/fonts/RubikMonoOne-Regular.ttf", true }, { "build/fonts/PressStart2P-Regular.ttf", false },
	};
	int loaded = 0;
	for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
		char err[200] = "";
		bust_font *f = bust_font_load(fonts[i].file, err, sizeof err);
		if (!f) {
			continue;
		}
		loaded++;
		int missing = 0;
		char list[512] = "";
		for (u32 cp = 0x21; cp < 0x3000; cp++) {
			if (!(seen[cp / 32] & (1u << (cp % 32)))) {
				continue;
			}
			if (cp >= 0x7f && cp < 0xa1) {
				continue;   /* controls, no-break space */
			}
			if (bust_font_glyph(f, cp) > 0) {
				continue;
			}
			missing++;
			size_t n = strlen(list);
			if (n + 12 < sizeof list) {
				snprintf(list + n, sizeof list - n, " U+%04X", (unsigned)cp);
			}
		}
		if (missing && fonts[i].must) {
			printf("FAIL: %s lacks %d characters:%s\n", fonts[i].file, missing, list); failures++;
		} else {
			printf("  %s: %d characters missing%s%s\n", fonts[i].file, missing, missing ? ":" : "", list);
		}
		bust_font_close(f);
	}
	if (!loaded) {
		printf("no fonts in build/fonts: skipped\nOK\n"); return 0;
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
