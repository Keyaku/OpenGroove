/* ui_font.c — the port's small proportional text from the HUD's 5 x 7 glyphs. */
#include "ui_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "font_text.h"
#include "hud.h"

enum { CELL = 8, COLS = 16, ROWS = 7, ATLAS_W = CELL * COLS, ATLAS_H = CELL * ROWS, SPACE_W = 3 };

/* The atlas's seventh row (cells 96..): the accent marks, each in its cell's top two rows, and a dotless i. */
enum { MARK_NONE = -1, MARK_ACUTE = 0, MARK_GRAVE, MARK_CIRCUMFLEX, MARK_DIAERESIS, MARK_TILDE, MARK_CEDILLA, MARK_COUNT };
enum { CELL_MARK0 = 96, CELL_DOTLESS_I = 96 + MARK_COUNT };
static char const *const mark_rows[MARK_COUNT][2] = {
	{ "...#.", "..#.." },   /* acute */
	{ ".#...", "..#.." },   /* grave */
	{ "..#..", ".#.#." },   /* circumflex */
	{ ".#.#.", "....." },   /* diaeresis: one row, a row clear of the letter */
	{ ".##.#", "#..#." },   /* tilde */
	{ "..#..", ".##.." },   /* cedilla: drawn under the letter */
};

static u32 g_tex;
static bust_renderer *g_owner;

/* The first and last lit column of glyph `c` (0..4); -1 / -1 for a blank one. */
static void glyph_span(char const c, int *const first, int *const last)
{
	u8 const *const g = bust_hud_glyph5x7(c);
	*first = -1; *last = -1;
	for (int col = 0; col < 5; col++) {
		if (g[col]) {
			if (*first < 0) {
				*first = col;
			}
			*last = col;
		}
	}
}

static int glyph_advance(char c)
{
	int a, b;
	glyph_span(c, &a, &b);
	return a < 0 ? SPACE_W : b - a + 2;
}

static void mark_span(int m, int *const first, int *const last)
{
	*first = -1; *last = -1;
	for (int col = 0; col < 5; col++) {
		if (mark_rows[m][0][col] == '#' || mark_rows[m][1][col] == '#') {
			if (*first < 0) {
				*first = col;
			}
			*last = col;
		}
	}
}

/* One character of UTF-8 text as the font draws it: up to two ASCII glyphs (ß as "ss", œ as "oe"), a mark over (under, for
 * the cedilla) the first, upside down (¿, ¡), or the dotless i under a mark. */
typedef struct { char base[3]; int mark; bool flip, dotless; } ui_char;

/* The code point at *p (UTF-8; a broken sequence is its first byte), *p moved past it. */
static int next_cp(char const **p)
{
	u8 const *const s = (u8 const *)*p;
	int cp = s[0], n = 1;
	if (s[0] >= 0xc0 && s[0] < 0xe0 && (s[1] & 0xc0) == 0x80) {
		cp = ((s[0] & 0x1f) << 6) | (s[1] & 0x3f); n = 2;
	} else if (s[0] >= 0xe0 && s[0] < 0xf0 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80) {
		cp = ((s[0] & 0x0f) << 12) | ((s[1] & 0x3f) << 6) | (s[2] & 0x3f); n = 3;
	}
	*p += n;
	return cp;
}

static ui_char map_cp(int const cp)
{
	ui_char u = { { 0 }, MARK_NONE, false, false };
	static struct { char const *letters; int mark; } const accented[] = {
		{ "àèìòù", MARK_GRAVE }, { "áéíóúý", MARK_ACUTE }, { "âêîôû", MARK_CIRCUMFLEX }, { "äëïöüÿ", MARK_DIAERESIS },
		{ "ãñõ", MARK_TILDE }, { "ç", MARK_CEDILLA },
		{ "ÀÈÌÒÙ", MARK_GRAVE }, { "ÁÉÍÓÚÝ", MARK_ACUTE }, { "ÂÊÎÔÛ", MARK_CIRCUMFLEX }, { "ÄËÏÖÜ", MARK_DIAERESIS },
		{ "ÃÑÕ", MARK_TILDE }, { "Ç", MARK_CEDILLA },
	};
	static char const plain_lower[] = "aeiouy", plain_upper[] = "AEIOUY";
	if (cp >= 32 && cp < 127) {
		u.base[0] = (char)cp; return u;
	}
	for (size_t k = 0; k < sizeof accented / sizeof accented[0]; k++) {
		char const *q = accented[k].letters;
		int i = 0;
		while (*q) {
			int c = next_cp(&q);
			if (c != cp) {
				i++;
				continue;
			}
			u.mark = accented[k].mark;
			/* the base: the letters of each set follow a e i o u y (n for ñ, c for ç, o for õ, a for ã) */
			bool const upper = cp < 0xe0;
			if (cp == 0xf1 || cp == 0xd1) {
				u.base[0] = upper ? 'N' : 'n';
			} else if (cp == 0xe7 || cp == 0xc7) {
				u.base[0] = upper ? 'C' : 'c';
			} else if (cp == 0xe3 || cp == 0xc3) {
				u.base[0] = upper ? 'A' : 'a';
			} else if (cp == 0xf5 || cp == 0xd5) {
				u.base[0] = upper ? 'O' : 'o';
			} else {
				u.base[0] = upper ? plain_upper[i] : plain_lower[i];   /* the vowel sets list a e i o u (y) in order */
			}
			if (u.base[0] == 'i') {
				u.dotless = true;
			}
			return u;
		}
	}
	switch (cp) {
	case 0xdf: memcpy(u.base, "ss", 3); break;        /* ß */
	case 0x153: memcpy(u.base, "oe", 3); break;       /* œ */
	case 0x152: memcpy(u.base, "OE", 3); break;       /* Œ */
	case 0xbf: u.base[0] = '?'; u.flip = true; break; /* ¿ */
	case 0xa1: u.base[0] = '!'; u.flip = true; break; /* ¡ */
	case 0x2018: case 0x2019: u.base[0] = '\''; break;
	case 0x201c: case 0x201d: case 0xab: case 0xbb: u.base[0] = '"'; break;
	case 0x2013: case 0x2014: u.base[0] = '-'; break;
	case 0x2026: memcpy(u.base, "..", 3); break;     /* … as two dots and the third below */
	case 0xa0: u.base[0] = ' '; break;
	default: u.base[0] = '?'; break;
	}
	return u;
}

static int char_advance(ui_char const *u)
{
	int w = 0;
	for (int i = 0; u->base[i]; i++) {
		w += glyph_advance(u->base[i]);
	}
	if (!strcmp(u->base, "..")) {
		w += glyph_advance('.');
	}
	return w;
}

u32 bust_ui_font_texture(bust_renderer *const r)
{
	if (g_tex && g_owner == r) {
		return g_tex;
	}
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = ATLAS_W; t.h = ATLAS_H;
	t.index = calloc(ATLAS_W * ATLAS_H, 1);
	t.clut = calloc(256, sizeof(u16));
	if (!t.index || !t.clut) {
		free(t.index); free(t.clut); return 0;
	}
	t.clut_count = 1;
	t.clut[1] = 0x7fff;   /* index 0 clear (black 0 is transparent), 1 white */
	for (int ch = 32; ch < 128; ch++) {
		u8 const *const g = bust_hud_glyph5x7((char)ch);
		int a, b;
		glyph_span((char)ch, &a, &b);
		int const cx = ((ch - 32) % COLS) * CELL, cy = ((ch - 32) / COLS) * CELL;
		for (int col = a; a >= 0 && col <= b; col++) {
			for (int row = 0; row < 7; row++) {
				if (g[col] & (1u << row)) {
					t.index[(cy + row) * ATLAS_W + cx + col - a] = 1;
				}
			}
		}
	}
	for (int m = 0; m < MARK_COUNT; m++) {   /* the marks, from their first lit column */
		int a, b;
		mark_span(m, &a, &b);
		int const cx = ((CELL_MARK0 + m) % COLS) * CELL, cy = ((CELL_MARK0 + m) / COLS) * CELL;
		for (int row = 0; row < 2; row++) {
			for (int col = a; a >= 0 && col <= b; col++) {
				if (mark_rows[m][row][col] == '#') {
					t.index[(cy + row) * ATLAS_W + cx + col - a] = 1;
				}
			}
		}
	}
	{   /* the dotless i: i without its dot (row 0) */
		u8 const *const g = bust_hud_glyph5x7('i');
		int a, b;
		glyph_span('i', &a, &b);
		int const cx = (CELL_DOTLESS_I % COLS) * CELL, cy = (CELL_DOTLESS_I / COLS) * CELL;
		for (int col = a; a >= 0 && col <= b; col++) {
			for (int row = 1; row < 7; row++) {
				if (g[col] & (1u << row)) {
					t.index[(cy + row) * ATLAS_W + cx + col - a] = 1;
				}
			}
		}
	}
	g_tex = bust_gfx_upload_texture(r, &t);
	bust_gfx_lettering(r, g_tex);
	g_owner = r;
	free(t.index); free(t.clut);
	return g_tex;
}

void bust_ui_font_free(bust_renderer *const r)
{
	if (g_tex && g_owner == r) {
		bust_gfx_free_texture(r, g_tex);
	}
	g_tex = 0; g_owner = NULL;
}

static bool text_log_once(char const *const s)
{
	static int on = -1;
	if (on < 0) {
		char const *e = getenv("BUST_TEXT_LOG"); on = e && *e && *e != '0';
	}
	if (!on || !s || !*s) {
		return false;
	}
	enum { SEEN = 512 };
	static u32 seen[SEEN];
	static int n;
	u32 h = 2166136261u;
	for (char const *p = s; *p; p++) {
		h = (h ^ (u8)*p) * 16777619u;
	}
	for (int i = 0; i < n; i++) {
		if (seen[i] == h) {
			return false;
		}
	}
	if (n < SEEN) {
		seen[n++] = h;
	}
	return true;
}

static int g_cuts;
static char g_cut_last[96];

int bust_text_cuts(char *const last, size_t const size)
{
	if (last && size) {
		snprintf(last, size, "%s", g_cut_last);
	}
	return g_cuts;
}

void bust_text_cuts_reset(void)
{
	g_cuts = 0;
	g_cut_last[0] = 0;
}

void bust_text_log_cut(char const *const full, char const *const shown, int const room)
{
	if (strcmp(full, shown)) {
		g_cuts++;
		snprintf(g_cut_last, sizeof g_cut_last, "%s", full);
	}
	if (strcmp(full, shown) && text_log_once(full)) {
		bust_infof("text: cut \"%s\" to \"%s\" (room %d px)\n", full, shown, room);
	}
}

void bust_text_log_edge(char const *const s, int const x0, int const x1, int const frame_w)
{
	if ((x0 < 0 || x1 > frame_w) && text_log_once(s)) {
		bust_infof("text: \"%s\" at x %d..%d, the frame 0..%d\n", s, x0, x1, frame_w);
	}
}

/* Japanese (LANGUAGES.md "Japanese"): DotGothic16 at the line's pitch; it breaks between any two characters */
enum { JA_SIZE = 9 };

int bust_ui_text_width(char const *const s)
{
	if (bust_text_is_cjk(s)) {
		return bust_font_text_width(NULL, BUST_TF_JAPANESE, s, JA_SIZE);
	}
	int w = 0;
	for (char const *p = s; p && *p;) {
		ui_char const u = map_cp(next_cp(&p)); w += char_advance(&u);
	}
	return w > 0 ? w - 1 : 0;
}

static void quad(bust_renderer *const r, u32 const tex, int const cell, int const w, int x, int const y, int const h, bool const flip, u32 const rgb)
{
	int const u = (cell % COLS) * CELL, v = (cell / COLS) * CELL;
	bust_poly p;
	bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	if (flip) {
		bust_poly_window(&p, tex, 0, (f32)u, (f32)(v + h), (f32)(u + w), (f32)v);
	} else {
		bust_poly_window(&p, tex, 0, (f32)u, (f32)v, (f32)(u + w), (f32)(v + h));
	}
	/* the texel's white times the shade: 0x80 is the texel as it is */
	bust_poly_flat(&p, (u8)(((rgb >> 16) & 0xff) * 0x80 / 0xff), (u8)(((rgb >> 8) & 0xff) * 0x80 / 0xff),
		(u8)((rgb & 0xff) * 0x80 / 0xff), 0);
	bust_gfx_submit(r, &p);
}

int bust_ui_text(bust_renderer *const r, int x, int const y, char const *const s, u32 const rgb)
{
	if (s && bust_text_is_cjk(s)) {
		bust_text_log_edge(s, x, x + bust_ui_text_width(s), bust_gfx_width(r));
		bust_font_text_draw(r, BUST_TF_JAPANESE, s, x, y - 1, JA_SIZE, rgb, 0xff000000u);
		return bust_ui_text_width(s);
	}
	u32 const tex = bust_ui_font_texture(r);
	if (s) {
		bust_text_log_edge(s, x, x + bust_ui_text_width(s), bust_gfx_width(r));
	}
	int const x0 = x;
	for (char const *p = s; tex && p && *p;) {
		ui_char const u = map_cp(next_cp(&p));
		bool const ellipsis = !strcmp(u.base, "..");
		int const glyphs = ellipsis ? 3 : (int)strlen(u.base);
		for (int i = 0; i < glyphs; i++) {
			char const ch = u.base[i] ? u.base[i] : '.';
			int a, b;
			glyph_span(ch, &a, &b);
			if (a >= 0) {
				int const gw = b - a + 1;
				quad(r, tex, i == 0 && u.dotless ? CELL_DOTLESS_I : ch - 32, gw, x, y, 7, u.flip, rgb);
				if (i == 0 && u.mark != MARK_NONE) {
					/* a lower-case letter's mark in its cell's two free top rows, a capital's in the two rows above it, the
					 * cedilla in the two under the line */
					int ma, mb;
					mark_span(u.mark, &ma, &mb);
					int const mw = mb - ma + 1, mx = x + (gw - mw + 1) / 2;
					bool const capital = ch >= 'A' && ch <= 'Z';
					int const my = u.mark == MARK_CEDILLA ? y + 7 : capital ? y - 2 : y;
					quad(r, tex, CELL_MARK0 + u.mark, mw, mx, my, 2, false, rgb);
				}
			}
			x += glyph_advance(ch);
		}
	}
	return x > x0 ? x - x0 - 1 : 0;
}

bool bust_ui_text_fit(char const *const s, int const max_w, char *const out, int const size)
{
	if (!out || size <= 0) {
		return false;
	}
	snprintf(out, (size_t)size, "%s", s ? s : "");
	if (bust_ui_text_width(out) <= max_w) {
		return false;
	}
	int n = (int)strlen(out);
	while (n > 0) {
		while (n > 0) {   /* the last whole UTF-8 character: its continuation bytes, then its first */
			u8 const c = (u8)out[n - 1];
			out[--n] = 0;
			if ((c & 0xc0) != 0x80) {
				break;
			}
		}
		while (n > 0 && out[n - 1] == ' ') {
			out[--n] = 0;
		}
		char t[512];
		snprintf(t, sizeof t, "%s...", out);
		if (bust_ui_text_width(t) <= max_w) {
			snprintf(out, (size_t)size, "%s", t); bust_text_log_cut(s, out, max_w); return true;
		}
	}
	snprintf(out, (size_t)size, "...");
	bust_text_log_cut(s, out, max_w);
	return true;
}

int bust_ui_text_wrap(char const *const s, int const max_w, char lines[][BUST_UI_LINE_MAX], int const max_lines, bool *const overflow)
{
	if (overflow) {
		*overflow = false;
	}
	int n = 0;
	char const *p = s ? s : "";
	while (*p == ' ') {
		p++;
	}
	while (*p && n < max_lines) {
		int best = 0;
		for (int e = 0;;) {   /* the longest run of whole words that fits */
			while (p[e] == ' ') {
				e++;
			}
			while (p[e] && p[e] != ' ' && p[e] != '\n') {
				e++;
			}
			if (e >= BUST_UI_LINE_MAX - 1) {
				break;
			}
			char cand[BUST_UI_LINE_MAX];
			memcpy(cand, p, (size_t)e); cand[e] = 0;
			if (bust_ui_text_width(cand) > max_w) {
				break;
			}
			best = e;
			if (!p[e] || p[e] == '\n') {
				break;   /* the text's end, or its own line break */
			}
		}
		if (!best) {   /* one word too long for a line: cut it */
			best = 1;
			char cand[BUST_UI_LINE_MAX];
			while (best < BUST_UI_LINE_MAX - 1 && ((u8)p[best] & 0xc0) == 0x80) {
				best++;   /* the first whole character */
			}
			while (p[best] && p[best] != '\n' && best < BUST_UI_LINE_MAX - 1) {
				int e = best + 1;
				while (((u8)p[e] & 0xc0) == 0x80) {
					e++;
				}
				if (e >= BUST_UI_LINE_MAX - 1) {
					break;
				}
				memcpy(cand, p, (size_t)e); cand[e] = 0;
				if (bust_ui_text_width(cand) > max_w) {
					break;
				}
				best = e;
			}
		}
		memcpy(lines[n], p, (size_t)best); lines[n][best] = 0;
		n++;
		p += best;
		if (*p == '\n') {
			p++;
		}
		while (*p == ' ') {
			p++;
		}
	}
	if (*p && n > 0) {   /* more than the lines hold: the last one ends in "..." */
		char rest[BUST_UI_LINE_MAX * 2];
		snprintf(rest, sizeof rest, "%s %s", lines[n - 1], p);
		bust_ui_text_fit(rest, max_w, lines[n - 1], BUST_UI_LINE_MAX);
		if (overflow) {
			*overflow = true;
		}
	}
	return n;
}
