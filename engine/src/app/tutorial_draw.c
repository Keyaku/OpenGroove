/* tutorial_draw.c — the Tutorial's lessons on screen (tutorial_draw.h). */
#include "tutorial_draw.h"

#include <stdio.h>
#include <string.h>

#include "../game/scoring.h"
#include "../script/layout.h"
#include "frontend_draw.h"
#include "hit.h"
#include "hud.h"
#include "pad_icons.h"
#include "translate.h"
#include "ui_font.h"

enum {
	PAD = 6,            /* a box's padding */
	LINES_MAX = 10,
	ICON_ROW_H = 17,    /* the sample icons' row in a box */
	PRESS_H = 15,       /* the press line's plate */
	BOX_GAP = 5,        /* between two boxes of a column */
};

/* What a box points at. */
typedef enum {
	AT_NONE = 0,
	AT_MOVES,       /* the prompt bar's five move boxes */
	AT_CONFIRM,     /* its confirm box */
	AT_BAR,         /* the beat bar */
	AT_GAUGE,       /* the human's level plate */
	AT_SECOND,      /* the second prompt row */
	AT_STOCK,       /* the human's attack icons */
	AT_ENEMY,       /* the opponent's prompt bar */
	AT_ROUTES       /* both prompt rows */
} target;

/* The icons shown under a box's text. */
typedef enum { ICONS_NONE = 0, ICONS_ARROWS, ICONS_CONFIRMS } samples;

/* A page's box: its sentence's id (lang/<letter>_text.txt) and English text, its place in the 512-wide frame (x, y, width;
 * the height follows the text) and what it points at. */
typedef struct {
	char const *id;
	char const *text;
	s16 x, y, w;
	u8 at;
	u8 icons;
} box_def;

enum { BOXES_MAX = 3 };
static box_def const g_pages[BUST_TUT_PAGE_COUNT][BOXES_MAX] = {
	[BUST_TUT_PAGE_HUD] = {
		{ "tutorial.hud.moves", "MOVES: enter the arrows shown here, in order, at your own pace. The bar flashes on beats 1, 2 and 3.", 264, 22, 236, AT_MOVES, ICONS_ARROWS },
		{ "tutorial.hud.confirm", "CONFIRM: then finish the move with this button, right on beat 4, when its box flashes.", 264, 92, 236, AT_CONFIRM, ICONS_CONFIRMS },
		{ "tutorial.hud.bar", "BEAT BAR: one bar of music. Land your beat 4 press in the green zone. The white line marks your press.", 264, 162, 236, AT_BAR, ICONS_NONE },
	},
	[BUST_TUT_PAGE_FREEZE] = {
		{ "tutorial.freeze", "FREEZE! You chained moves all the way to the last one. Each move in a chain scores more than the one before, and the Freeze that ends it scores the most.", 136, 40, 240, AT_NONE, ICONS_NONE },
	},
	[BUST_TUT_PAGE_GAUGE] = {
		{ "tutorial.gauge", "ENTHUSIASM: how far the crowd is behind you, in 7 levels. Moves raise it, misses lower it. Your Freeze took it to level 2. Higher levels bring harder moves that score more.", 200, 120, 256, AT_GAUGE, ICONS_NONE },
	},
	[BUST_TUT_PAGE_SECOND] = {
		{ "tutorial.second", "A SECOND BAR: now you choose. Enter either move. The lower bar is harder and scores more.", 264, 60, 236, AT_SECOND, ICONS_NONE },
	},
	[BUST_TUT_PAGE_ATTACKS] = {
		{ "tutorial.attacks", "ATTACKS: each icon is one attack on your opponent. They are switched off for now.", 110, 50, 250, AT_STOCK, ICONS_NONE },
	},
	[BUST_TUT_PAGE_ENEMY] = {
		{ "tutorial.enemy", "YOUR OPPONENT has its own display on the right: moves, Enthusiasm, attacks. The higher score when the song ends wins.", 20, 30, 250, AT_ENEMY, ICONS_NONE },
	},
	[BUST_TUT_PAGE_RESET] = {
		{ "tutorial.reset", "Time for a real battle. The song starts over, without the beat bar: follow the flashing boxes and the music.", 136, 80, 240, AT_NONE, ICONS_NONE },
	},
	[BUST_TUT_PAGE_DODGE] = {
		{ "tutorial.dodge", "ATTACK INCOMING! If it lands, your opponent takes most of your Enthusiasm and you miss your next moves. Dodge it on beat 4.", 116, 34, 280, AT_NONE, ICONS_NONE },
	},
	[BUST_TUT_PAGE_ATTACK] = {
		{ "tutorial.attack", "YOUR ATTACKS are on. An attack is entered on beat 4, in place of a move, and uses up one icon.", 110, 50, 250, AT_STOCK, ICONS_NONE },
	},
	[BUST_TUT_PAGE_SOLO] = {
		{ "tutorial.solo", "SOLO: you dance alone while your opponent waits, then you swap. Two routes show: pick one and stay on it. The lower route scores more. A solo lasts 2 or 4 bars. No attacks or dodges during one.", 264, 30, 236, AT_ROUTES, ICONS_NONE },
	},
	[BUST_TUT_PAGE_FINAL] = {
		{ "tutorial.final", "That's everything there is to teach. The rest of the song is yours: give it all you've got!", 136, 80, 240, AT_NONE, ICONS_NONE },
	},
	[BUST_TUT_PAGE_SECRET] = {
		{ "tutorial.secret", "Well, well... a secret route! Looks like somebody has been here before. Every dancer has a move set all of their own, secrets included. Go and find the rest!", 136, 60, 240, AT_NONE, ICONS_NONE },
	},
	[BUST_TUT_PAGE_SECRET_SHORT] = {
		{ "tutorial.secret_short", "A secret route! So you know about those... but not when to use them. In a short solo it scores far less than the routes on screen. Save it for a long one, where it beats them both.", 136, 60, 240, AT_NONE, ICONS_NONE },
	},
};

/* The press lines (id, English): the confirm's, the dodge's, the attack's, the touch screen's confirm. */
static char const *const g_press[4][2] = {
	{ "tutorial.press.continue", "Press %b to continue" },
	{ "tutorial.press.dodge", "Press %b to dodge!" },
	{ "tutorial.press.attack", "Press %b to attack!!" },
	{ "tutorial.press.tap", "Tap to continue" },
};
static char const *press_text(int const need) { return bust_tr_id(g_press[need][0], g_press[need][1]); }

char const *bust_tutorial_text(int const page, int const box)
{
	if (page < 0 || page >= BUST_TUT_PAGE_COUNT || box < 0 || box >= BOXES_MAX) {
		return NULL;
	}
	return g_pages[page][box].text;
}

char const *bust_tutorial_press_text(int const need) { return 0 <= need && need < 4 ? g_press[need][1] : NULL; }

bool bust_tutorial_translated(int const page, int const box)
{
	if (page < 0) {   /* a press line */
		return 0 <= box && box < 4 && press_text(box) != g_press[box][1];
	}
	char const *const en = bust_tutorial_text(page, box);
	return en && bust_tr_id(g_pages[page][box].id, en) != en;
}

/* `rgb` at `k` of 256. */
static u32 scaled(u32 const rgb, int const k)
{
	return ((rgb >> 16 & 0xff) * (u32)k >> 8) << 16 | ((rgb >> 8 & 0xff) * (u32)k >> 8) << 8 | ((rgb & 0xff) * (u32)k >> 8);
}

/* A line from (x0, y0) to (x1, y1), two units thick, added to what is under it. */
static void line(bust_renderer *const r, int const x0, int const y0, int const x1, int const y1, u32 const rgb)
{
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.nverts = 4;
	q.double_sided = true;
	q.blend = BUST_BLEND_ADDITIVE;
	/* thick across its shorter extent */
	bool const steep = (y1 > y0 ? y1 - y0 : y0 - y1) > (x1 > x0 ? x1 - x0 : x0 - x1);
	f32 const dx = steep ? 2.0f : 0.0f, dy = steep ? 0.0f : 2.0f;
	q.x[0] = (f32)x0; q.y[0] = (f32)y0;
	q.x[1] = (f32)x1; q.y[1] = (f32)y1;
	q.x[2] = (f32)x1 + dx; q.y[2] = (f32)y1 + dy;
	q.x[3] = (f32)x0 + dx; q.y[3] = (f32)y0 + dy;
	for (int k = 0; k < 4; k++) {
		q.r[k] = (u8)(rgb >> 16); q.g[k] = (u8)(rgb >> 8); q.b[k] = (u8)rgb;
	}
	bust_gfx_submit(r, &q);
}

/* A frame round the rectangle, two units thick, added to what is under it. */
static void frame(bust_renderer *const r, int const x, int const y, int const w, int const h, u32 const rgb)
{
	bust_gfx_tile(r, x - 2, y - 2, w + 4, 2, rgb, 0, BUST_BLEND_ADDITIVE);
	bust_gfx_tile(r, x - 2, y + h, w + 4, 2, rgb, 0, BUST_BLEND_ADDITIVE);
	bust_gfx_tile(r, x - 2, y, 2, h, rgb, 0, BUST_BLEND_ADDITIVE);
	bust_gfx_tile(r, x + w, y, 2, h, rgb, 0, BUST_BLEND_ADDITIVE);
}

/* The HUD part a box points at, in the 512-wide frame; false when it has none. */
static bool target_rect(bust_battle_state const *const b, int const at, int *const x, int *const y, int *const w, int *const h)
{
	s16 const *const pr = bust_layv("hud.prompt"), *const br = bust_layv("practice.bar"), *const lv = bust_layv("hud_art.level"),
		*const sk = bust_layv("hud.stock");
	int const hp = b->human, row = pr[1] - pr[0];
	switch (at) {
	case AT_MOVES:   *x = hp * pr[8] + pr[4];             *y = pr[0] + pr[5]; *w = 5 * pr[3];         *h = pr[7];       return true;
	case AT_CONFIRM: *x = hp * pr[8] + pr[4] + 5 * pr[3]; *y = pr[0] + pr[5]; *w = pr[6];             *h = pr[7];       return true;
	case AT_BAR:     *x = hp * br[1] + br[0];             *y = br[2] + row;   *w = br[3];             *h = br[4];       return true;
	case AT_GAUGE:   *x = lv[hp];                         *y = lv[2];         *w = lv[6];             *h = lv[7];       return true;
	case AT_SECOND:  *x = hp * pr[8] + pr[4];             *y = pr[1] + pr[5]; *w = 5 * pr[3] + pr[6]; *h = pr[7];       return true;
	case AT_STOCK:   *x = hp * sk[1] + sk[0];             *y = sk[2];         *w = 2 * sk[3];         *h = sk[4];       return true;
	case AT_ENEMY:   *x = (1 - hp) * pr[8] + pr[4];       *y = pr[0] + pr[5]; *w = 5 * pr[3] + pr[6]; *h = pr[7];       return true;
	case AT_ROUTES:  *x = hp * pr[8] + pr[4];             *y = pr[0] + pr[5]; *w = 5 * pr[3] + pr[6]; *h = row + pr[7]; return true;
	default: return false;
	}
}

/* A box's lines and height. */
static int box_wrap(box_def const *const d, char lines[LINES_MAX][BUST_UI_LINE_MAX], int *const h)
{
	bool over = false;
	int const n = bust_ui_text_wrap(bust_tr_id(d->id, d->text), d->w - 2 * PAD, lines, LINES_MAX, &over);
	*h = 2 * PAD + n * BUST_UI_FONT_LINE - 2 + (d->icons ? ICON_ROW_H : 0);
	return n;
}

/* A page's boxes' tops: each at its place, or under the box before it in the same column when that one's text runs
 * longer (a language's longer sentences). */
static void page_tops(int const page, int y[BOXES_MAX])
{
	int bottom = 0;
	for (int i = 0; i < BOXES_MAX; i++) {
		box_def const *const d = &g_pages[page][i];
		y[i] = 0;
		if (!d->text) {
			continue;
		}
		char lines[LINES_MAX][BUST_UI_LINE_MAX];
		int h = 0;
		box_wrap(d, lines, &h);
		y[i] = i > 0 && g_pages[page][i - 1].text && g_pages[page][i - 1].x == d->x && bottom + BOX_GAP > d->y ? bottom + BOX_GAP : d->y;
		bottom = y[i] + h;
	}
}

int bust_tutorial_page_bottom(int const page, bool *const cut)
{
	int y[BOXES_MAX], bottom = 0;
	if (cut) {
		*cut = false;
	}
	if (page < 0 || page >= BUST_TUT_PAGE_COUNT) {
		return 0;
	}
	page_tops(page, y);
	for (int i = 0; i < BOXES_MAX; i++) {
		box_def const *const d = &g_pages[page][i];
		if (!d->text) {
			continue;
		}
		char lines[LINES_MAX][BUST_UI_LINE_MAX];
		int h = 0;
		bool over = false;
		bust_ui_text_wrap(bust_tr_id(d->id, d->text), d->w - 2 * PAD, lines, LINES_MAX, &over);
		box_wrap(d, lines, &h);
		if (cut && over) {
			*cut = true;
		}
		bottom = y[i] + h > bottom ? y[i] + h : bottom;
	}
	return bottom;
}

int bust_tutorial_press_width(int const need)
{
	return 0 <= need && need < 4 ? bust_ui_text_width(press_text(need)) + 22 : 0;
}

/* The press line at the frame's bottom: the sentence with the button where its %b is, on a dark plate. Not faded. */
static void press_line(bust_renderer *const r, bust_tutorial const *const t, bust_battle_state const *const b)
{
	bool const touch = bust_padicons_scheme()->touch;
	int nib = 0;
	if (t->need == BUST_TUT_NEED_DODGE) {
		nib = bust_tutorial_face(b, BUST_CODE_STEAL);
	} else if (t->need == BUST_TUT_NEED_ATTACK) {
		nib = bust_tutorial_face(b, BUST_CODE_ATTACK);
	}
	/* a face button of the round: the prompts' own picture of it (the icon set, the key bound); the confirm: the menus' */
	int const iw = nib ? 22 : touch ? 0 : bust_fe_named_action(r, 0, 0, BUST_FE_ICON_CONFIRM, false);
	char const *const full = press_text(t->need == BUST_TUT_NEED_CONFIRM && (touch || !iw) ? 3 : (int)t->need);
	char left[BUST_UI_LINE_MAX] = "", right[BUST_UI_LINE_MAX] = "";
	char const *const mark = strstr(full, "%b");
	if (mark) {
		snprintf(left, sizeof left, "%.*s", (int)(mark - full), full);
		snprintf(right, sizeof right, "%s", mark + 2);
	} else {
		snprintf(left, sizeof left, "%s", full);
	}
	int const lw = bust_ui_text_width(left), rw = bust_ui_text_width(right), mid = mark ? iw : 0;
	int const total = lw + mid + rw, cx = bust_gfx_width(r) / 2;
	int const y = bust_gfx_view_bottom(r) - PRESS_H - 6;
	int x = cx - total / 2;
	bust_gfx_tile(r, x - 8, y, total + 16, PRESS_H, 0xa0a0a0u, 0, BUST_BLEND_SUBTRACTIVE);
	bust_ui_text(r, x, y + 4, left, 0xffffffu);
	x += lw;
	if (mark && nib) {
		if (!bust_hud_face(r, b->human, x, y + 1, 22, 13, nib, true)) {
			static int const btn[9] = { -1, BUST_BTN_TOP, BUST_BTN_RIGHT, -1, BUST_BTN_BOTTOM, -1, -1, -1, BUST_BTN_LEFT };
			bust_fe_named_button(r, x + 3, y + 2, btn[nib], true);
		}
	} else if (mark) {
		bust_fe_named_action(r, x, y + 2, BUST_FE_ICON_CONFIRM, true);   /* in the 2D layer, over the round's picture */
	}
	x += mid;
	bust_ui_text(r, x, y + 4, right, 0xffffffu);
	if (t->need == BUST_TUT_NEED_CONFIRM) {   /* a click or a tap anywhere is the confirm */
		bust_hit_add(BUST_HIT_PAD, BUST_PAD_CROSS, 0, 0, bust_gfx_width(r), BUST_GFX_HEIGHT);
	}
}

void bust_tutorial_draw(bust_renderer *const r, bust_tutorial const *const t, bust_battle_state const *const b, bust_hud_art const *const hud)
{
	if (!t->on || !t->frozen || t->page < 0 || t->page >= BUST_TUT_PAGE_COUNT) {
		return;
	}
	int const ox = bust_gfx_origin_x(r), oy = bust_gfx_origin_y(r);
	/* the fade: the boxes darken through its first half, the text and the lines brighten through its second */
	int const k = t->fade * 256 / BUST_TUT_FADE;
	int const kb = k * 2 > 256 ? 256 : k * 2, kt = k * 2 > 256 ? k * 2 - 256 : 0;
	int tops[BOXES_MAX];
	page_tops(t->page, tops);
	for (int i = 0; i < BOXES_MAX; i++) {
		box_def const *const d = &g_pages[t->page][i];
		if (!d->text) {
			continue;
		}
		char lines[LINES_MAX][BUST_UI_LINE_MAX];
		int h = 0;
		int const n = box_wrap(d, lines, &h);
		int const x = ox + d->x, y = oy + tops[i];
		int tx, ty, tw, th;
		if (target_rect(b, d->at, &tx, &ty, &tw, &th)) {
			tx += ox; ty += oy;
			u32 const gold = scaled(0xffd040u, kt * 3 / 4);
			frame(r, tx, ty, tw, th, gold);
			/* from the box's side nearest the part to the part's nearest side, each at its middle */
			int const bx = tx + tw / 2 < x           ? x         : tx + tw / 2 > x + d->w ? x + d->w    : tx + tw / 2;
			int const by = bx == x || bx == x + d->w ? y + h / 2 : ty + th / 2 < y        ? y           : y + h;
			int const px = bx <= tx                  ? tx - 2    : bx >= tx + tw          ? tx + tw + 2 : bx;
			int const py = by <= ty                  ? ty - 2    : by >= ty + th          ? ty + th + 2 : ty + th / 2;
			line(r, bx, by, px, py, gold);
		}
		bust_gfx_tile(r, x, y, d->w, h, scaled(0xb8b8b8u, kb), 0, BUST_BLEND_SUBTRACTIVE);
		frame(r, x + 2, y + 2, d->w - 4, h - 4, scaled(0x304878u, kt));
		for (int l = 0; l < n; l++) {
			bust_ui_text(r, x + PAD, y + PAD + l * BUST_UI_FONT_LINE, lines[l], scaled(0xf4f4f4u, kt));
		}
		/* the icons the box talks about, in the icon set in force: the four arrows, the two confirm buttons */
		if (d->icons && hud && kt >= 128) {
			static u8 const arrows[4] = { 0x10, 0x20, 0x40, 0x80 }, confirms[1] = { 6 };
			int const pitch = bust_lay_i("hud.prompt", 3), iy = tops[i] + PAD + n * BUST_UI_FONT_LINE + 1;
			if (d->icons == ICONS_ARROWS) {
				bust_hud_art_prompt_row(hud, r, b->human, arrows, 4, d->x + PAD - 2 * pitch, iy, 0, 0, 0);
			} else {
				bust_hud_art_prompt_row(hud, r, b->human, confirms, 1, d->x + PAD - 5 * pitch, iy, 0, 0, 0);
			}
		}
	}
	if (t->fade_dir >= 0) {
		press_line(r, t, b);
	}
}
