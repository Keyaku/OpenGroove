/* test_ui_font.c — the port's small proportional font (app/ui_font.h): widths by the glyphs' own columns, the "..." cut, the
 * help box's wrap, the text drawn in its colour. */
#include <stdio.h>
#include <string.h>

#include "../src/app/ui_font.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	printf("test: the small font\n");
	CHECK(bust_ui_text_width("iii") < bust_ui_text_width("WWW"), "proportional (%d < %d)", bust_ui_text_width("iii"), bust_ui_text_width("WWW"));
	CHECK(bust_ui_text_width("") == 0 && bust_ui_text_width("A") == 5, "A is 5 wide (%d)", bust_ui_text_width("A"));
	char out[64];
	CHECK(!bust_ui_text_fit("SHORT", 200, out, sizeof out) && !strcmp(out, "SHORT"), "a fitting text stays");
	CHECK(bust_ui_text_fit("A RATHER LONG LINE OF TEXT", 60, out, sizeof out) && bust_ui_text_width(out) <= 60 &&
		strstr(out, "...") == out + strlen(out) - 3, "a long one is cut with ... (%s)", out);
	char lines[2][BUST_UI_LINE_MAX];
	bool over = true;
	int n = bust_ui_text_wrap("one two three", 400, lines, 2, &over);
	CHECK(n == 1 && !over && !strcmp(lines[0], "one two three"), "one line (%d)", n);
	char longer[600] = "";
	for (int i = 0; i < 60; i++) {
		strcat(longer, "word ");
	}
	n = bust_ui_text_wrap(longer, 100, lines, 2, &over);
	CHECK(n == 2 && over && bust_ui_text_width(lines[1]) <= 100 && strstr(lines[1], "..."), "two lines, the second cut (%s)", lines[1]);
	n = bust_ui_text_wrap("SLOT 1\n42%", 400, lines, 2, &over);
	CHECK(n == 2 && !over && !strcmp(lines[0], "SLOT 1") && !strcmp(lines[1], "42%"), "a line break of the text's own (%d: %s / %s)", n, lines[0], lines[1]);

	bust_renderer *const r = bust_gfx_create(64, 16);
	bust_gfx_begin(r, 0);
	bust_ui_text(r, 2, 2, "HI", 0xff0000u);
	bust_gfx_end(r);
	u32 const *const px = bust_gfx_pixels(r);
	int red = 0, other = 0;
	for (int i = 0; i < 64 * 16; i++) {
		u32 const c = px[i] & 0xffffff;
		if (c == 0) {
			continue;
		}
		if ((c & 0xff0000) >= 0xf00000 && !(c & 0xffff)) {
			red++;
		} else {
			other++;
		}
	}
	CHECK(red >= 15 && other == 0, "drawn in red (%d red, %d other)", red, other);
	{   /* accented letters (the translated help): as wide as their base, a mark drawn over (above a capital, under for the
		 * cedilla); ß as ss; a cut or a wrap never splits a UTF-8 character */
		CHECK(bust_ui_text_width("\xc3\xa9t\xc3\xa9") == bust_ui_text_width("ete"), "été as wide as ete");
		CHECK(bust_ui_text_width("\xc3\x89") == bust_ui_text_width("E"), "É as wide as E");
		CHECK(bust_ui_text_width("Stra\xc3\x9f" "e") == bust_ui_text_width("Strasse"), "ß as ss");
		CHECK(bust_ui_text_width("\xc2\xbf") == bust_ui_text_width("?"), "¿ as wide as ?");
		char cut[64];
		bust_ui_text_fit("\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 20, cut, sizeof cut);
		bool whole = true;
		for (char const *q = cut; *q; q++) {
			if ((u8)*q == 0xc3 && ((u8)q[1] & 0xc0) != 0x80) {
				whole = false;
			}
		}
		CHECK(whole && strstr(cut, "..."), "a cut keeps whole characters (%s)", cut);
		bust_gfx_begin(r, 0);
		bust_ui_text(r, 2, 6, "e", 0xffffffu);
		bust_gfx_end(r);
		int plain = 0;
		for (int i = 0; i < 64 * 16; i++) {
			plain += (px[i] & 0xffffff) != 0;
		}
		bust_gfx_begin(r, 0);
		bust_ui_text(r, 2, 6, "\xc3\xa9", 0xffffffu);
		bust_gfx_end(r);
		int acc = 0, above = 0;
		for (int i = 0; i < 64 * 16; i++) {
			if (px[i] & 0xffffff) {
				acc++;
				if (i / 64 < 8) {
					above++;
				}
			}
		}
		CHECK(acc == plain + 2 && above == 2, "é is e and two mark pixels in its cell's top rows (%d vs %d, %d up there)", acc, plain, above);
		bust_gfx_begin(r, 0);
		bust_ui_text(r, 2, 6, "\xc3\x89", 0xffffffu);
		bust_gfx_end(r);
		int cap_above = 0;
		for (int i = 0; i < 64 * 16; i++) {
			if ((px[i] & 0xffffff) && i / 64 < 6) {
				cap_above++;
			}
		}
		CHECK(cap_above == 2, "É's mark in the two rows over the capital (%d)", cap_above);
	}
	bust_ui_font_free(r);
	bust_gfx_destroy(r);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
