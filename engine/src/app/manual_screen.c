/* manual_screen.c — the in-game manual (manual_screen.h). */
#include "manual_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/lang.h"
#include "../game/matcher.h"
#include "../script/bdat.h"
#include "../script/layout.h"
#include "../script/menu.h"
#include "ascifont.h"
#include "hit.h"
#include "hud.h"
#include "pad_icons.h"
#include "translate.h"
#include "ui_font.h"

typedef enum { K_TITLE, K_TEXT, K_ITEM, K_KEY, K_FIGURE, K_DANCER, K_COUNT } kind;
static char const *const g_kind_name[K_COUNT] = { "title", "text", "item", "key", "figure", "dancer" };

typedef enum { F_PROMPTS, F_CONFIRMS, F_BEAT_BAR, F_LEVELS, F_ATTACKS, F_ROUTES, F_COUNT } figure;
static char const *const g_figure_name[F_COUNT] = { "prompts", "confirms", "beat_bar", "levels", "attacks", "routes" };
static int const g_figure_h[F_COUNT] = { 26, 20, 24, 34, 22, 42 };

/* The buttons a `key` block names. */
typedef enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_CIRCLE, B_CROSS, B_TRIANGLE, B_SQUARE, B_START, B_SELECT, B_L1, B_R1, B_CONFIRM, B_BACK, B_ATTACK,
	B_DODGE, B_COUNT } button;
static char const *const g_button_name[B_COUNT] = { "up", "down", "left", "right", "circle", "cross", "triangle", "square", "start", "select", "l1", "r1",
	"confirm", "back", "attack", "dodge" };

enum {
	BLOCKS_MAX = 256, TEXT_MAX = 256, PAGES_MAX = 16,
	NOTES_MAX = 1024,   /* a dancer's notes in any language (UTF-8) */
	MARGIN_X = 36,        /* the page's side margins in the 512-wide frame */
	KEY_W = 50,           /* a key block's button column (the widest cap: a pad's OPTIONS) */
	ITEM_W = 8,           /* an item's bullet column */
	PARA_GAP = 4,         /* between two blocks */
	TITLE_H = 18,
	FOOT_H = 14,          /* the page number's line */
	LINES_MAX = 12,
	CARD_W = 84, CARD_H = 51,   /* a dancer block's card; its text beside it */
	CARD_GAP = 8,
};

typedef struct {
	u8 kind, arg;          /* K_*; a key's B_*, a figure's F_* */
	u8 tab, page;
	char code[8];          /* a dancer block's dancer */
	char id[32];           /* the text's id in the languages' sentence files ("manual." + the row's) */
	char text[TEXT_MAX];   /* English: the key of the language's text */
} block;

static struct {
	bool read, ok;
	int tabs;
	char tab_name[BUST_MANUAL_TABS_MAX][24];
	int pages[BUST_MANUAL_TABS_MAX];
	block *blocks;
	int count;
} g;

void bust_manual_reset(void)
{
	free(g.blocks);
	memset(&g, 0, sizeof g);
}

static int find(char const *const *const names, int const n, char const *const s)
{
	for (int i = 0; i < n; i++) {
		if (!strcmp(names[i], s)) {
			return i;
		}
	}
	return -1;
}

/* The content, read once from data/manual.bdat (a mod's copy wins: script/menu.h bust_data_file). */
static bool content(void)
{
	if (g.read) {
		return g.ok;
	}
	g.read = true;
	bdat const *const f = bust_data_file("manual");
	int const st = f ? bdat_section(f, "tabs") : -1, sm = f ? bdat_section(f, "manual") : -1;
	if (st < 0 || sm < 0) {
		return false;
	}
	while (g.tabs < BUST_MANUAL_TABS_MAX && bdat_text_at(f, st, "names", g.tabs, g.tab_name[g.tabs], sizeof g.tab_name[0])) {
		g.tabs++;
	}
	int const rows = bdat_rows(f, sm);
	g.blocks = calloc((size_t)(rows > 0 ? rows : 1), sizeof *g.blocks);
	if (!g.blocks || g.tabs < 1) {
		return false;
	}
	int page[BUST_MANUAL_TABS_MAX] = { 0 };
	bool used[BUST_MANUAL_TABS_MAX] = { false };
	for (int r = 0; r < rows && g.count < BLOCKS_MAX; r++) {
		char tab[24], kd[16], key[24], id[24], text[TEXT_MAX];
		if (!bdat_row_text(f, sm, r, 0, tab, sizeof tab) || !bdat_row_text(f, sm, r, 1, kd, sizeof kd) || !bdat_row_text(f, sm, r, 2, key, sizeof key)
			|| !bdat_row_text(f, sm, r, 3, id, sizeof id) || !bdat_row_text(f, sm, r, 4, text, sizeof text)) {
			continue;
		}
		int t = -1;
		for (int i = 0; i < g.tabs; i++) {
			if (!strcmp(g.tab_name[i], tab)) {
				t = i;
			}
		}
		if (t < 0) {
			bust_warnf("manual.bdat:%d: no section %s; the row is left out\n", bdat_row_line(f, sm, r), tab);
			continue;
		}
		if (!strcmp(kd, "page")) {
			if (page[t] + 1 < PAGES_MAX) {
				page[t]++;
			}
			continue;
		}
		int const k = find(g_kind_name, K_COUNT, kd);
		if (k < 0) {
			bust_warnf("manual.bdat:%d: no kind %s; the row is left out\n", bdat_row_line(f, sm, r), kd);
			continue;
		}
		block *const b = &g.blocks[g.count];
		b->kind = (u8)k;
		b->tab = (u8)t;
		b->page = (u8)page[t];
		snprintf(b->text, sizeof b->text, "%s", text);
		snprintf(b->id, sizeof b->id, "manual.%s", id);
		if (k == K_KEY) {
			int const btn = find(g_button_name, B_COUNT, key);
			if (btn < 0) {
				bust_warnf("manual.bdat:%d: no button %s; the row is left out\n", bdat_row_line(f, sm, r), key);
				continue;
			}
			b->arg = (u8)btn;
		} else if (k == K_FIGURE) {
			int const fig = find(g_figure_name, F_COUNT, key);
			if (fig < 0) {
				bust_warnf("manual.bdat:%d: no figure %s; the row is left out\n", bdat_row_line(f, sm, r), key);
				continue;
			}
			b->arg = (u8)fig;
			b->text[0] = 0;
		} else if (k == K_DANCER) {
			snprintf(b->code, sizeof b->code, "%.7s", key);
		}
		used[t] = true;
		g.count++;
	}
	for (int t = 0; t < g.tabs; t++) {
		g.pages[t] = used[t] ? page[t] + 1 : 0;
	}
	g.ok = g.count > 0;
	return g.ok;
}

int bust_manual_tabs(void) { return content() ? g.tabs : 0; }
int bust_manual_pages(int const tab) { return content() && tab >= 0 && tab < g.tabs ? g.pages[tab] : 0; }

bool bust_manual_block(int const tab, int const page, int i, char const **const kd, char const **const text, char const **const id)
{
	if (!content()) {
		return false;
	}
	for (int k = 0; k < g.count; k++) {
		block const *const b = &g.blocks[k];
		if (b->tab != tab || b->page != page) {
			continue;
		}
		if (i == 0) {
			*kd = g_kind_name[b->kind];
			*text = b->text;
			*id = b->id;
			return true;
		}
		i--;
	}
	return false;
}

/* The page's text column. */
static int text_width(void) { return 512 - 2 * MARGIN_X; }

bool bust_manual_dancer_notes(char const *const code, char *const out, size_t const n)
{
	bdat const *const f = bust_asset_file("lore/dancers");
	char const letter[2] = { bust_lang_text_letter(), 0 };
	char const *const langs[2] = { letter, "E" };
	for (int l = 0; f && code && l < 2; l++) {
		int const sec = bdat_section(f, langs[l]);
		for (int r = 0; sec >= 0 && r < bdat_rows(f, sec); r++) {
			char c[8];
			if (bdat_row_text(f, sec, r, 0, c, sizeof c) && !strcmp(c, code)) {
				return bdat_row_text(f, sec, r, 1, out, n);
			}
		}
	}
	return false;
}

/* A dancer block's lines: the dancer's notes (into buf), or the common line while the dancer is not open yet. */
static char const *dancer_text(block const *const b, bool const open, char *const buf, size_t const n)
{
	if (!open) {
		return bust_tr_id("manual.dancer.locked", "You have yet to meet this dancer.");
	}
	return bust_manual_dancer_notes(b->code, buf, n) ? buf : "";
}

/* A dancer block's text ran past its card's lines since the last bust_manual_page_height (the check's). */
static bool g_dancer_over;

/* A block's wrapped lines and its height. */
static int block_lines(block const *const b, char lines[LINES_MAX][BUST_UI_LINE_MAX], int *const h)
{
	if (b->kind == K_TITLE) {
		*h = TITLE_H;
		return 0;
	}
	if (b->kind == K_FIGURE) {
		*h = g_figure_h[b->arg];
		return 0;
	}
	bool over = false;
	int const w = text_width() - (b->kind == K_KEY ? KEY_W : b->kind == K_ITEM ? ITEM_W : b->kind == K_DANCER ? CARD_W + CARD_GAP : 0);
	char notes[NOTES_MAX];
	int const n = bust_ui_text_wrap(b->kind == K_DANCER ? dancer_text(b, true, notes, sizeof notes) : bust_tr_id(b->id, b->text), w, lines, LINES_MAX, &over);
	*h = n * BUST_UI_FONT_LINE;
	if (b->kind == K_DANCER) {
		g_dancer_over = g_dancer_over || over || *h > CARD_H;
		*h = CARD_H;
	}
	if (b->kind == K_KEY && *h < 13) {
		*h = 13;   /* a button's height */
	}
	return n;
}

int bust_manual_page_height(int const tab, int const page)
{
	if (!content()) {
		return 0;
	}
	int total = 0;
	g_dancer_over = false;
	for (int k = 0; k < g.count; k++) {
		block const *const b = &g.blocks[k];
		if (b->tab != tab || b->page != page) {
			continue;
		}
		char lines[LINES_MAX][BUST_UI_LINE_MAX];
		int h = 0;
		block_lines(b, lines, &h);
		total += h + PARA_GAP;
	}
	return g_dancer_over ? 9999 : total;   /* a dancer's text past its card counts as a page too long */
}

/* The page's lines: from under the tabs to the page number's line above the bar, on the console's shortest frame (the
 * 240 lines of NTSC-U and the Japanese disc, centred in the 256: their last line is 247). */
int bust_manual_page_room(void) { return 248 - bust_lay_i("manual.top", 0) - BUST_FE_BAR_H - FOOT_H; }

bool bust_manual_open(bust_manual *const m)
{
	memset(m, 0, sizeof *m);
	if (!content()) {
		return false;
	}
	for (int t = 0; t < g.tabs; t++) {
		if (g.pages[t] > 0) {
			m->tab = t;
			break;
		}
	}
	m->open = true;
	return true;
}

/* Goes to a page: the turn's slide from the one shown. */
static bool go(bust_manual *const m, int const tab, int const page, int const dir)
{
	if (tab == m->tab && page == m->page) {
		return false;
	}
	m->from_tab = m->tab;
	m->from_page = m->page;
	m->tab = tab;
	m->page = page;
	m->slide = BUST_MANUAL_SLIDE;
	m->slide_dir = dir;
	return true;
}

/* The next section with pages from `tab` in direction `dir`. */
static int next_tab(int tab, int const dir)
{
	for (int n = 0; n < g.tabs; n++) {
		tab = (tab + dir + g.tabs) % g.tabs;
		if (g.pages[tab] > 0) {
			return tab;
		}
	}
	return tab;
}

bool bust_manual_tab(bust_manual *const m, int const tab)
{
	if (!m->open || tab < 0 || tab >= g.tabs || g.pages[tab] <= 0) {
		return false;
	}
	return go(m, tab, 0, tab > m->tab ? 1 : -1);
}

bool bust_manual_input(bust_manual *const m, u32 const pressed)
{
	m->cue = 0;
	if (!m->open) {
		return false;
	}
	if (pressed & BUST_PAD_BACK) {
		m->open = false;
		m->cue = BUST_FE_CUE_BACK;
		return true;
	}
	bool moved = false;
	if (pressed & BUST_PAD_RIGHT) {
		/* past a section's last page: the next section's first */
		if (m->page + 1 < g.pages[m->tab]) {
			moved = go(m, m->tab, m->page + 1, 1);
		} else if (next_tab(m->tab, 1) > m->tab) {
			moved = go(m, next_tab(m->tab, 1), 0, 1);
		}
	} else if (pressed & BUST_PAD_LEFT) {
		if (m->page > 0) {
			moved = go(m, m->tab, m->page - 1, -1);
		} else if (next_tab(m->tab, -1) < m->tab) {
			int const t = next_tab(m->tab, -1);
			moved = go(m, t, g.pages[t] - 1, -1);
		}
	} else if (pressed & BUST_PAD_R1) {
		int const t = next_tab(m->tab, 1);
		moved = go(m, t, 0, 1);
	} else if (pressed & BUST_PAD_L1) {
		int const t = next_tab(m->tab, -1);
		moved = go(m, t, 0, -1);
	}
	if (moved) {
		m->cue = BUST_FE_SEL_CUE_MOVE;
	}
	return moved || (pressed & (BUST_PAD_LEFT | BUST_PAD_RIGHT | BUST_PAD_L1 | BUST_PAD_R1 | BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_CROSS | BUST_PAD_START)) != 0;
}

void bust_manual_tick(bust_manual *const m, int const ticks)
{
	if (m->slide > 0) {
		m->slide -= ticks > 0 ? ticks : 0;
		if (m->slide < 0) {
			m->slide = 0;
		}
	}
}

/* A key block's button at (x, y), in the icon set in force; its width (never 0: a button the set has no picture for is its
 * name on a cap, bust_fe_named_button). `draw` false measures. */
static int draw_button(bust_renderer *const r, bust_hud_art const *const hud, int const btn, int const x, int const y, bool const draw)
{
	static u8 const arrow[4] = { 0x10, 0x40, 0x80, 0x20 };   /* up, down, left, right */
	static int const arrow_pos[4] = { BUST_BTN_UP, BUST_BTN_DOWN, BUST_BTN_DLEFT, BUST_BTN_DRIGHT };
	static int const face_nib[4] = { 2, 4, 1, 8 }, face_pos[4] = { BUST_BTN_RIGHT, BUST_BTN_BOTTOM, BUST_BTN_TOP, BUST_BTN_LEFT };
	bool const sheet = hud && hud->tex_btn;   /* the disc's prompt page: its arrows, its circle and cross */
	if (btn <= B_RIGHT) {
		if (!sheet) {
			return bust_fe_named_button(r, x, y + 1, arrow_pos[btn], draw);
		}
		if (draw) {
			bust_hud_art_prompt_row(hud, r, 0, &arrow[btn], 1, x - bust_gfx_origin_x(r) - 5 * bust_lay_i("hud.prompt", 3), y, 0, 0, 0);
		}
		return 22;
	}
	int face = -1;
	if (btn >= B_CIRCLE && btn <= B_SQUARE) {
		face = btn - B_CIRCLE;
	} else if (btn == B_ATTACK) {
		face = 2;   /* the triangle of every dancer's free list (scoring.h BUST_CODE_ATTACK) */
	} else if (btn == B_DODGE) {
		face = 3;   /* the square (BUST_CODE_STEAL) */
	}
	if (face >= 0) {
		if (bust_padicons_scheme()->kind != BUST_ICONS_ORIGINAL) {   /* the prompts' own picture of it: the set's symbol, the key bound */
			if (draw) {
				bust_hud_face(r, 0, x, y, 22, 13, face_nib[face], true);
			}
			return 22;
		}
		if (face < 2 && sheet) {   /* the disc's own circle and cross */
			u8 const step = (u8)face_nib[face];
			if (draw) {
				bust_hud_art_prompt_row(hud, r, 0, &step, 1, x - bust_gfx_origin_x(r) - 5 * bust_lay_i("hud.prompt", 3), y, 0, 0, 0);
			}
			return 22;
		}
		return bust_fe_named_button(r, x + 3, y + 1, face_pos[face], draw);
	}
	static int const action[B_COUNT] = { [B_START] = BUST_FE_ICON_APPLY, [B_SELECT] = BUST_FE_ICON_HELP, [B_L1] = BUST_FE_ICON_L1, [B_R1] = BUST_FE_ICON_R1,
		[B_CONFIRM] = BUST_FE_ICON_CONFIRM, [B_BACK] = BUST_FE_ICON_BACK };
	return bust_fe_named_action(r, x, y + 1, action[btn], draw);
}

int bust_manual_button_width(bust_hud_art const *const hud, char const *const name)
{
	int const btn = find(g_button_name, B_COUNT, name);
	return btn < 0 ? 0 : draw_button(NULL, hud, btn, 0, 0, false);
}

/* A figure, `h` high from (x, y), centred in the text column. */
static void draw_figure(bust_renderer *const r, bust_hud_art const *const hud, block const *const b, int const x, int const y)
{
	int const ox = bust_gfx_origin_x(r), w = text_width(), pitch = bust_lay_i("hud.prompt", 3);
	s16 const *const pr = bust_layv("hud.prompt");
	int const bar_w = 5 * pitch + pr[6], bx = x + (w - bar_w) / 2;
	switch (b->arg) {
	case F_PROMPTS: {   /* a move in its bar: three arrows and the button, the markers under them */
		static u8 const steps[4] = { 0x10, 0x20, 0x40, 2 };
		bust_hud_art_markers(hud, r, bx - ox, y + 2 + pr[5], 0, 0, false);
		bust_hud_art_prompt_row(hud, r, 0, steps, 4, bx - ox + pr[2] - pr[4], y + 2, 0, 0, 0);
		break;
	}
	case F_CONFIRMS: {
		static u8 const both[1] = { 6 };
		bust_hud_art_prompt_row(hud, r, 0, both, 1, x - ox + (w - 2 * pitch) / 2 - 5 * pitch, y + 2, 0, 0, 0);
		break;
	}
	case F_BEAT_BAR: {   /* practice's bar as it stands a little before beat 4: the backing, the green zone, a press, the marker, the frame */
		s16 const *const br = bust_layv("practice.bar");
		int const bw = br[3], bh = br[4], x0 = x + (w - bw) / 2, y0 = y + 3;
		bust_gfx_tile(r, x0, y0, bw, bh, 0x303030u, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0 + bw * 3 / 4 - 9, y0, 18, bh, 0x00a825u, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0 + bw * 3 / 4 - 2, y0, 2, bh, 0xffffffu, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0 + bw / 2, y0, 2, bh, 0x808080u, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0, y0, bw, 2, 0xffff00u, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0, y0 + bh, bw + 2, 2, 0xffff00u, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0, y0, 2, bh, 0xffff00u, 0, BUST_BLEND_OPAQUE);
		bust_gfx_tile(r, x0 + bw, y0, 2, bh, 0xffff00u, 0, BUST_BLEND_OPAQUE);
		break;
	}
	case F_LEVELS: {   /* the gauge at level 7 */
		s16 const *const lv = bust_layv("hud_art.level");
		bust_gfx_tile(r, x + (w - lv[6]) / 2 - 2, y + 1, lv[6] + 4, lv[7] + 4, 0x909090u, 0, BUST_BLEND_OPAQUE);
		bust_hud_art_level_plate(hud, r, x + (w - lv[6]) / 2, y + 3, 6);
		break;
	}
	case F_ATTACKS: {
		s16 const *const sk = bust_layv("hud.stock");
		for (int i = 0; i < 2; i++) {
			bust_hud_art_stock_icon(hud, r, x + w / 2 - sk[3] + i * sk[3], y + 4, true);
		}
		break;
	}
	case F_ROUTES: {   /* two bars, the lower the harder */
		static u8 const upper[4] = { 0x80, 0x20, 0x40, 2 }, lower[5] = { 0x10, 0x10, 0x20, 0x80, 4 };
		int const row = pr[1] - pr[0];
		bust_hud_art_markers(hud, r, bx - ox, y + 2 + pr[5], 0, 0, false);
		bust_hud_art_prompt_row(hud, r, 0, upper, 4, bx - ox + pr[2] - pr[4], y + 2, 0, 0, 0);
		bust_hud_art_markers(hud, r, bx - ox, y + 2 + row + pr[5], 0, 0, false);
		bust_hud_art_prompt_row(hud, r, 0, lower, 5, bx - ox + pr[2] - pr[4], y + 2 + row, 0, 0, 0);
		break;
	}
	default:
		break;
	}
}

/* A page at x offset `dx` (its slide), its blocks from `top` down. */
static void draw_page(bust_renderer *const r, bust_fe_art const *const art, bust_hud_art const *const hud, bust_frontend const *const fe, int const tab,
	int const page, int const dx, int const top)
{
	int const ox = bust_gfx_origin_x(r), x = ox + MARGIN_X + dx;
	int y = top;
	for (int k = 0; k < g.count; k++) {
		block const *const b = &g.blocks[k];
		if (b->tab != tab || b->page != page) {
			continue;
		}
		char lines[LINES_MAX][BUST_UI_LINE_MAX];
		int h = 0;
		int const n = block_lines(b, lines, &h);
		switch (b->kind) {
		case K_TITLE: {
			char const *const t = bust_tr(b->text);
			if (art && bust_ascifont_ready(&art->font)) {
				bust_ascifont_draw(&art->font, r, 0, 0, x, y, t, 2, 2);
			} else {
				bust_hud_word(r, x, y + 2, t, 0x00ffd040u);
			}
			bust_gfx_tile(r, x, y + TITLE_H - 4, text_width(), 1, 0x405a90u, 0, BUST_BLEND_OPAQUE);
			break;
		}
		case K_FIGURE:
			draw_figure(r, hud, b, x, y);
			break;
		case K_DANCER: {
			/* the card, and beside it the dancer's lines; a dancer not open yet gets the same line as any other */
			int slot = -1;
			for (int i = 0; i < bust_fe_slot_count(); i++) {
				if (!strcmp(bust_roster_codes[bust_fe_slot_dancer(i)], b->code)) {
					slot = i;
				}
			}
			bust_fe_draw_dancer_card(art, r, fe, slot, x, y, CARD_W, CARD_H);
			char dl[LINES_MAX][BUST_UI_LINE_MAX];
			bool over = false;
			char notes[NOTES_MAX];
			char const *const text = dancer_text(b, bust_fe_dancer_card_open(fe, slot), notes, sizeof notes);
			int const dn = bust_ui_text_wrap(text, text_width() - CARD_W - CARD_GAP, dl, LINES_MAX, &over);
			for (int l = 0; l < dn && (l + 1) * BUST_UI_FONT_LINE <= CARD_H + 2; l++) {
				bust_ui_text(r, x + CARD_W + CARD_GAP, y + 2 + l * BUST_UI_FONT_LINE, dl[l], 0xf0f0f0u);
			}
			break;
		}
		default: {
			int const tx = x + (b->kind == K_KEY ? KEY_W : b->kind == K_ITEM ? ITEM_W : 0);
			if (b->kind == K_ITEM) {
				bust_gfx_tile(r, x + 1, y + 2, 3, 3, 0xffd040u, 0, BUST_BLEND_OPAQUE);
			} else if (b->kind == K_KEY) {
				if (draw_button(r, hud, b->arg, x, y, true) <= 0) {
					bust_warnf("manual: nothing drawn for the %s button\n", g_button_name[b->arg]);
				}
			}
			int const ty = b->kind == K_KEY && n == 1 ? y + 3 : y;
			for (int l = 0; l < n; l++) {
				bust_ui_text(r, tx, ty + l * BUST_UI_FONT_LINE, lines[l], 0xf0f0f0u);
			}
			break;
		}
		}
		y += h + PARA_GAP;
	}
}

void bust_manual_draw(bust_manual const *const m, bust_renderer *const r, bust_fe_art const *const art, bust_hud_art const *const hud, bust_frontend const *const fe,
	u32 const ticks)
{
	if (!m->open || !content()) {
		return;
	}
	/* the list's frame: the noise, the title band, the sections as its tabs, the bar */
	char const *names[BUST_MANUAL_TABS_MAX];
	for (int t = 0; t < g.tabs; t++) {
		names[t] = bust_tr(g.tab_name[t]);
	}
	bust_fe_set_list_tabs(names, g.tabs, m->tab);
	bust_fe_draw_list(art, r, ticks, bust_tr("MANUAL"), NULL, 0, 0);
	int const ox = bust_gfx_origin_x(r), w = bust_gfx_width(r);
	int const top = bust_lay_i("manual.top", 0), bottom = bust_gfx_view_bottom(r) - BUST_FE_BAR_H - FOOT_H;
	/* a dark sheet under the page: the small text is not legible on the menus' noise */
	bust_gfx_tile(r, ox + MARGIN_X - 12, top - 5, text_width() + 24, bottom + FOOT_H - 2 - (top - 5), 0xd0d0d0u, 0, BUST_BLEND_SUBTRACTIVE);
	/* the page, and through a turn the one before it sliding out the other way */
	bust_gfx_set_clip_x(r, ox + MARGIN_X - 8, ox + 512 - MARGIN_X + 8);
	if (m->slide > 0) {
		int const span = text_width() + 16, at = span * m->slide / BUST_MANUAL_SLIDE;
		draw_page(r, art, hud, fe, m->from_tab, m->from_page, -m->slide_dir * (span - at), top);
		draw_page(r, art, hud, fe, m->tab, m->page, m->slide_dir * at, top);
	} else {
		draw_page(r, art, hud, fe, m->tab, m->page, 0, top);
	}
	bust_gfx_set_clip_x(r, 0, 0);
	/* a drag sideways across the page turns it */
	bust_hit_add(BUST_HIT_SWIPE, 0, ox + MARGIN_X - 8, top, ox + 512 - MARGIN_X + 8, bottom);
	/* the page's number between two arrows, each a target */
	char num[24];
	snprintf(num, sizeof num, "%d / %d", m->page + 1, g.pages[m->tab]);
	int const nw = bust_ui_text_width(num), cx = w / 2, fy = bottom + 3;
	bust_ui_text(r, cx - nw / 2, fy, num, 0xc0c0c0u);
	bool const first = m->page == 0 && next_tab(m->tab, -1) >= m->tab, last = m->page + 1 >= g.pages[m->tab] && next_tab(m->tab, 1) <= m->tab;
	if (!first) {
		bust_ui_text(r, cx - nw / 2 - 22, fy, "<", 0xffd040u);
		bust_hit_add(BUST_HIT_PAD, BUST_PAD_LEFT, cx - nw / 2 - 40, fy - 4, cx - nw / 2 - 6, fy + 11);
	}
	if (!last) {
		bust_ui_text(r, cx + nw / 2 + 17, fy, ">", 0xffd040u);
		bust_hit_add(BUST_HIT_PAD, BUST_PAD_RIGHT, cx + nw / 2 + 6, fy - 4, cx + nw / 2 + 40, fy + 11);
	}
}
