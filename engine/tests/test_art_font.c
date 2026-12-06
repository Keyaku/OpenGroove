/* test_art_font.c — the fonts cut from the menus' lettering (app/art_font.h): every source word is cut whole (its fill
 * blobs match its letters, no opaque pixel left over), the letters are the words' own, and each letter put back at its
 * place in its word holds only the sheet's pixels there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/app/art_font.h"
#include "../src/pack/png.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

typedef struct { char const *archive; u16 u, v, w, h; char const *word; } src;

/* The word set from the atlas against the window: the pixels (indices) that differ, over the window's opaque columns. */
static int compare(bust_assets *const a, bust_renderer *const r, bust_art_font const *const f, src const *const s, int const si)
{
	bust_archive *const ar = bust_assets_archive(a, s->archive);
	bust_texture t;
	if (!ar || !bust_archive_texture(ar, 4, &t)) {
		return -1;
	}
	bust_texture const *const at = bust_gfx_texture(r, f->tex);
	int first = -1;
	for (int x = 0; x < s->w && first < 0; x++) {
		for (int y = 0; y < s->h; y++) {
			u8 i = t.index[(size_t)(s->v + y) * t.w + s->u + x];
			if (i && i <= 4) {
				first = x; break;
			}
		}
	}
	static u8 out[32][512];
	memset(out, 0, sizeof out);
	/* each letter at its place in the source word (the cut, not the spacing, is under test) */
	for (int k = 0; k < f->src[si].n; k++) {
		bust_art_glyph const *const g = &f->glyph[(u8)f->src[si].ch[k]];
		if (g->from != si || g->at != k) {
			continue;   /* another instance (the artist's letters vary between and within words) */
		}
		int x = f->src[si].x[k] - first;
		for (int y = 0; y < g->h; y++) {
			for (int gx = 0; gx < g->w; gx++) {
				u8 i = at->index[(size_t)y * at->w + g->u + gx];
				if (i && x + gx >= 0 && x + gx < 512) {
					out[y][x + gx] = i;
				}
			}
		}
	}
	int diff = 0;
	for (int y = 0; y < s->h; y++) {
		for (int xx = first; xx < s->w; xx++) {
			u8 i = t.index[(size_t)(s->v + y) * t.w + s->u + xx];
			if (i > 4) {
				i = 0;
			}
			/* a letter's pixel that is not the sheet's (its border drawn over a neighbour's fill, index 4 on an opaque pixel, is the
			 * repair art_font.c makes) */
			if (out[y][xx - first] && out[y][xx - first] != i && !(out[y][xx - first] == 4 && i)) {
				diff++;
			}
		}
	}
	bust_texture_free(&t);
	return diff;
}

int main(int const argc, char **const argv)
{
	setenv("XDG_CONFIG_HOME", "/tmp/bust-test-art-font-config", 1);   /* the cut letters, not a local font-custom pair */
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_art_font hf, rf;
	clock_t const t0 = clock();
	CHECK(bust_art_font_build(&hf, a, r, BUST_ART_FONT_HEADER), "the header font");
	CHECK(bust_art_font_build(&rf, a, r, BUST_ART_FONT_ROW), "the row font");
	bust_art_font mf;
	CHECK(bust_art_font_build(&mf, a, r, BUST_ART_FONT_MENU), "the menus' font");
	printf("  the cut styles and the menus' font built in %.1f ms (CPU)\n", (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC);
	{   /* the menus' font: every letter and digit, the ROW style's own 1 and 2 (their widths), the menu rows' palette rows */
		int n = 0;
		for (int c = '0'; c <= 'Z'; c++) {
			n += (c <= '9' || c >= 'A') && mf.glyph[c].on;
		}
		CHECK(n == 36, "the menus' font has A..Z and 0..9 (%d)", n);
		CHECK(mf.glyph['1'].w == rf.glyph['1'].w && mf.glyph['2'].w == rf.glyph['2'].w && mf.glyph['A'].w == hf.glyph['A'].w,
			"its 1 and 2 are the main menu's, its letters the headers'");
		bust_texture const *const mt = bust_gfx_texture(r, mf.tex);
		CHECK(mt && mt->clut_count > BUST_ART_FONT_PAL_ROW && mt->clut[BUST_ART_FONT_PAL_ROW * 256 + 4] == mt->clut[7 * 256 + 1]
			&& mt->clut[BUST_ART_FONT_PAL_ROW * 256 + 1] == mt->clut[7 * 256 + 4], "the menu rows' palette: row 7 with the indices turned");
	}
	printf("  header: %d words cut, %d pixels dropped, overlap %d, space %d\n", hf.words_cut, hf.dropped, hf.overlap, hf.space);
	printf("  row: %d words cut, %d pixels dropped, overlap %d, space %d\n", rf.words_cut, rf.dropped, rf.overlap, rf.space);
	CHECK(hf.words_cut == 6 && hf.dropped == 0, "every header word is cut whole");
	/* the row words' only unclaimed pixels are where two letters' corners meet (9 on the disc): a lost border
	 * pixel would raise the count */
	CHECK(rf.words_cut == 6 && rf.dropped <= 9, "every row word is cut, only the corner junctions left (%d)", rf.dropped);
	char have[2][64];
	bust_art_font const *const fs[2] = { &hf, &rf };
	for (int k = 0; k < 2; k++) {
		int n = 0;
		for (int c = 33; c < 127; c++) {
			if (fs[k]->glyph[c].on) {
				have[k][n++] = (char)c;
			}
		}
		have[k][n] = 0;
		printf("  %s letters: %s\n", k ? "row" : "header", have[k]);
	}
	/* the cut letters and the rest built from them (art_font.c synth_letters) */
	CHECK(!strcmp(have[0], "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "the header letters (%s)", have[0]);
	CHECK(!strcmp(have[1], "12ACDEGILMNOPRSTVWY"), "the row letters, cut (%s)", have[1]);   /* the menus' font takes its 1 and 2 */
	CHECK(bust_art_font_covers(&mf, "SYSTEM") && bust_art_font_covers(&mf, "SOUND") && bust_art_font_covers(&mf, "BACK")
		&& bust_art_font_covers(&mf, "CHEATS") && bust_art_font_covers(&mf, "EXTRA") && !bust_art_font_covers(&mf, "QUIZ?"), "coverage");
	/* the port's titles the headers' lettering can set (the rest stay in font 2) */
	CHECK(bust_art_font_covers(&hf, "CONTROLS") && bust_art_font_covers(&hf, "SYSTEM") && bust_art_font_covers(&hf, "CHEATS")
		&& bust_art_font_covers(&hf, "EXTRA") && bust_art_font_covers(&hf, "SAVES") && !bust_art_font_covers(&hf, "CONFIRM SETTINGS?"),
		"the titles the header font sets (no punctuation)");
	/* the source words in art_font.c's order (their index is the font's src[]) */
	static src const row_src[] = {
		{ "DFS1/MODESEL.DFS", 0, 72, 204, 17, "PLAYER GAME" }, { "DFS1/MODESEL.DFS", 208, 72, 14, 17, "1" },
		{ "DFS1/MODESEL.DFS", 224, 72, 22, 17, "2" }, { "DFS1/MODESEL.DFS", 0, 89, 136, 17, "PRACTICE" },
		{ "DFS1/MODESEL.DFS", 0, 106, 178, 17, "DANCE VIEW" }, { "DFS1/MODESEL.DFS", 0, 184, 137, 17, "OPTIONS" },
	};
	static src const hdr_src[] = {
		{ "DFS1/MODESEL.DFS", 128, 36, 112, 18, "MODE" }, { "DFS1/MODESEL.DFS", 124, 0, 122, 18, "SELECT" },
		{ "DFS1/SELECT_E.BPE", 0, 0, 190, 18, "CHARACTER" }, { "DFS1/OPTION.DFS", 0, 18, 144, 18, "OPTION" },
		{ "DFS1/OPTION.DFS", 0, 36, 126, 18, "SOUND" }, { "DFS1/OPTION.DFS", 144, 18, 108, 18, "GAME" },
	};
	for (int k = 0; k < 2; k++) {
		for (int i = 0; i < 6; i++) {
			src const *const sr = k ? &row_src[i] : &hdr_src[i];
			int const d = compare(a, r, k ? &rf : &hf, sr, i);
			printf("  %s %s, its own letters in place: %d pixels differ\n", k ? "row" : "header", sr->word, d);
			CHECK(d == 0, "%s %s: a letter holds a pixel the sheet does not (%d)", k ? "row" : "header", sr->word, d);
		}
	}
	{   /* the extracted files (fonts/<name>.png / .txt) load back to the same letters, index for index */
		char const *const dir = "build/test_art_font_out";
		CHECK(bust_art_font_extract(a, dir), "the fonts are written");
		for (int k = 0; k < 1; k++) {
			bust_art_font lf;
			bust_art_font const *const bf = &mf;
			bool const ok = bust_art_font_load(&lf, r, dir, BUST_ART_FONT_MENU);
			CHECK(ok && lf.height == bf->height && lf.overlap == bf->overlap && lf.space == bf->space, "font %d loads with its metrics", k);
			if (!ok) {
				continue;
			}
			bust_texture const *const ta = bust_gfx_texture(r, bf->tex), *const tb = bust_gfx_texture(r, lf.tex);
			int bad = 0;
			for (int c = 33; c < 127; c++) {
				bust_art_glyph const *const g = &bf->glyph[c], *const l = &lf.glyph[c];
				if (c == ' ') {
					continue;
				}
				if (g->on != l->on || (g->on && (g->w != l->w || g->h != l->h))) {
					bad++; continue;
				}   /* the file's cells move */
				for (int y = 0; g->on && y < g->h; y++) {
					for (int x = 0; x < g->w; x++) {
						bad += ta->index[(size_t)(g->v + y) * ta->w + g->u + x] != tb->index[(size_t)(l->v + y) * tb->w + l->u + x];
					}
				}
			}
			CHECK(bad == 0, "font %d: the loaded letters equal the cut ones (%d differ)", k, bad);
			bust_art_font_free(&lf, r);
		}
	}
	{   /* BUST_ART_PNG=<path>: the row font's lists set in it (palette rows 7 and 6), for a look by eye */
		char const *const png = getenv("BUST_ART_PNG");
		bust_texture const *const at = mf.tex ? bust_gfx_texture(r, mf.tex) : NULL;
		if (png && at) {
			static char const *lines[] = { "SOUND GAME SAVES", "CONTROLS", "SYSTEM BACK", "CHEATS EXTRA",
				"ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "0123456789", "#ABCDEFGHIJKLM", "#NOPQRSTUVWXYZ", "#0123456789", "#EXTRA SAVES" };
			enum { PW = 520, LH = 22 };
			int nl = BUST_ARRAY_LEN(lines), ph = nl * LH + 4;
			static u8 rgb[PW * 9 * 22 * 3 * 2];
			memset(rgb, 32, sizeof rgb);
			for (int li = 0; li < nl; li++) {
				/* the menus' font: a line starting with # in the titles' colours, the others in the menu rows' (the cursor's on line 2) */
				bool const hdr = lines[li][0] == '#';
				bust_art_font const *const pf = &mf;
				bust_texture const *const pat = bust_gfx_texture(r, pf->tex);
				int x = 4, row = hdr ? BUST_ART_FONT_PAL_TITLE : li == 1 ? BUST_ART_FONT_PAL_ROW_SEL : BUST_ART_FONT_PAL_ROW;
				bool prev = false;
				for (char const *p = lines[li] + hdr; *p; p++) {
					bust_art_glyph const *const g = &pf->glyph[(u8)*p];
					if (*p == ' ') {
						x += pf->space - (prev ? pf->overlap : 0); prev = false; continue;
					}
					if (!g->on) {
						continue;
					}
					if (prev) {
						x -= pf->overlap;
					}
					for (int y = 0; y < g->h; y++) {
						for (int gx = 0; gx < g->w; gx++) {
							u8 i = pat->index[(size_t)y * pat->w + g->u + gx];
							int px = x + gx, py = 2 + li * LH + y;
							if (!i || px >= PW || py >= ph) {
								continue;
							}
							u16 const c = pat->clut[row * 256 + i];
							u8 *d = &rgb[((size_t)py * PW + px) * 3];
							d[0] = (u8)((c & 31) << 3); d[1] = (u8)(((c >> 5) & 31) << 3); d[2] = (u8)(((c >> 10) & 31) << 3);
						}
					}
					x += g->w;
					prev = true;
				}
			}
			size_t len = 0;
			u8 *enc = bust_png_encode(rgb, PW, (u32)ph, 3, &len);
			FILE *const pf = enc ? fopen(png, "wb") : NULL;
			if (pf) {
				fwrite(enc, 1, len, pf); fclose(pf); printf("  wrote %s\n", png);
			}
			free(enc);
		}
	}
	{   /* BUST_ART_DUMP=<letters>: the row font's letters as text (one digit an index), for designing (BUST_ART_DUMP_HEADER=1: the
	     * header font's) */
		char const *const dump = getenv("BUST_ART_DUMP");
		bust_art_font const *const df = getenv("BUST_ART_DUMP_HEADER") ? &hf : &rf;   /* the header font's letters instead */
		bust_texture const *const at = df->tex ? bust_gfx_texture(r, df->tex) : NULL;
		for (char const *p = dump; p && *p && at; p++) {
			bust_art_glyph const *const g = &df->glyph[(u8)*p & 127];
			if (!g->on) {
				continue;
			}
			printf("%c w %d\n", *p, g->w);
			for (int y = 0; y < g->h; y++) {
				for (int x = 0; x < g->w; x++) {
					u8 const i = at->index[(size_t)y * at->w + g->u + x]; putchar(i ? '0' + i : '.');
				}
				putchar('\n');
			}
		}
	}
	bust_art_font_free(&mf, r);
	bust_art_font_free(&hf, r);
	bust_art_font_free(&rf, r);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
