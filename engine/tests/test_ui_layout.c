/* test_ui_layout.c — the settings pages' look by numbers (app/ui_probe.h): each page drawn for every tab and every row under the
 * cursor, at a narrow, a 4:3-like, a phone's (touch: no button icons) and a wide drawing space, in the five European languages, and read back
 * with each text's, icon's and plate's own pixels. It checks:
 *  - one font a role on a page, whichever tab is open, whichever row has the cursor and whatever the settings show (SHADERS
 *    with an effect chosen and without one): names, values, tabs, the bar's, the legend's;
 *  - a plate that holds its words in the middle (buttons, tabs, a choice in force, headings, the bar's and the legend's
 *    buttons) has them there, within a unit both ways, and every text on a plate stays inside the plate's pixels;
 *  - a plate meant to be pressed (all those but a heading) has a pointer target over its middle;
 *  - the bar's buttons keep the layout's margin from the frame's sides;
 *  - every plate and mark says how its width and height are decided (bust_ui_size), and, the page drawn at 480 and 683 wide
 *    side by side, a node of one rule at both has a FIXED size the same at both, and a CONTENT width the same wherever its
 *    words and icons are;
 *  - the tree (bust_ui_link): a walk from the root reaches every node once, each child names its parent, only plates and
 *    groups have children, a row's nodes are under its group, and bust_ui_find finds what a scan of the nodes finds;
 *  - a styled row drawn from its kept drawing is the one its function draws (script/ui_style.h bust_style_set_check), in all
 *    of the above and with the styled lists scrolling in a low frame; the legend pulses while a sound plays;
 *  - nothing of a screen is under the box of the saves' mark (app/save_mark.h), which shows over any of them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unistd.h>

#include "../src/app/cheevos_page.h"
#include "../src/app/hit.h"
#include "../src/app/packs.h"
#include "../src/app/packs_page.h"
#include "../src/app/pad_icons.h"
#include "../src/app/page_values.h"
#include "../src/app/save_mark.h"
#include "../src/app/shaders.h"
#include "../src/app/translate.h"
#include "../src/app/ui_probe.h"
#include "../src/format/lang.h"
#include "../src/pack/pack.h"
#include "../src/script/content.h"
#include "../src/script/layout.h"
#include "../src/script/page.h"
#include "../src/script/ui_style.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { if (failures < 200) { printf("FAIL: " __VA_ARGS__); printf("\n"); } failures++; } } while (0)

enum { MAX = 1024, ROLES = 32 };
static bust_ui_node g_buf[2][MAX];
static s16 g_inkbuf[2][MAX][4];
static bust_ui_node *g_node = g_buf[0];   /* the drawing checked */
static s16 (*g_ink)[4] = g_inkbuf[0];

/* The font each role of one page took first, and where, at each of a pass's widths (g_v the drawing's). */
static struct { char role[24]; int font; char where[96]; char text[40]; } g_roles_at[2][ROLES], *g_role;
static int g_count_at[2], g_v;
#define g_roles g_count_at[g_v]

/* A role as a page's column: what follows the widget ("choices.name" and "slider.name" are one column); a choice in force is a
 * value; the legend's two buttons are one. */
static void role_key(char const *const role, char *const out, size_t const n)
{
	char const *const dot = strchr(role, '.');
	char const *k = dot && strncmp(role, "bar.", 4) ? dot + 1 : role;
	if (!strcmp(k, "choice")) {
		k = "value";
	}
	if (!strcmp(k, "play") || !strcmp(k, "stop")) {
		k = "legend";
	}
	snprintf(out, n, "%s", k);
}

static bool has_ink(int const i) { return g_ink[i][2] > g_ink[i][0] && !(g_node[i].flags & BUST_UI_CUT); }

static void check_fonts(char const *const where, int const n)
{
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const t = &g_node[i];
		/* a title is drawn by its own chain (the sheets' words, the cut letters, the menus' font): check_title's */
		if (t->kind != BUST_UI_TEXT || (t->flags & BUST_UI_CUT) || !strcmp(t->role, "title")) {
			continue;
		}
		char key[24];
		role_key(t->role, key, sizeof key);
		int r = 0;
		while (r < g_roles && strcmp(g_role[r].role, key)) {
			r++;
		}
		if (r == g_roles && r < ROLES) {
			snprintf(g_role[r].role, sizeof g_role[r].role, "%s", key);
			g_role[r].font = t->font;
			snprintf(g_role[r].where, sizeof g_role[r].where, "%s", where);
			snprintf(g_role[r].text, sizeof g_role[r].text, "%s", t->text);
			g_roles++;
			continue;
		}
		CHECK(r == ROLES || g_role[r].font == t->font, "%s: \"%s\" (%s) in font %d, \"%s\" in font %d (%s)", where, t->text, key, t->font,
			g_role[r].text, g_role[r].font, g_role[r].where);
	}
}

static bool targeted(int const n, int const x, int const y)
{
	for (int k = 0; k < n; k++) {
		bust_ui_node const *const o = &g_node[k];
		if (o->kind == BUST_UI_TARGET && x >= o->x0 && x < o->x1 && y >= o->y0 && y < o->y1) {
			return true;
		}
	}
	return false;
}

static bool boxes_meet(s16 const *const a, s16 const *const b)
{
	return (a[0] > b[0] ? a[0] : b[0]) < (a[2] < b[2] ? a[2] : b[2]) && (a[1] > b[1] ? a[1] : b[1]) < (a[3] < b[3] ? a[3] : b[3]);
}

/* The saves' mark (app/save_mark.h) shows over any screen: nothing of the screen's own is under its box. */
static void check_save_mark(char const *const where, int const w, int const n)
{
	bust_lay_frame const f = bust_lay_frame_make(w, 0, 256);
	int const x1 = bust_lay_x("notice.save", 0, &f), y0 = bust_lay_y("notice.save", 1, &f);
	s16 const box[4] = { (s16)(x1 - BUST_SAVE_MARK_W), (s16)y0, (s16)x1, (s16)(y0 + BUST_SAVE_MARK_H) };
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const p = &g_node[i];
		bool const drawn = p->kind == BUST_UI_TEXT || p->kind == BUST_UI_PLATE || p->kind == BUST_UI_ICON || p->kind == BUST_UI_MARK;
		CHECK(!drawn || !has_ink(i) || !boxes_meet(g_ink[i], box), "%s: %s %s is under the saves' mark (%d..%d, %d..%d)", where, p->role, p->text,
			g_ink[i][0], g_ink[i][2], g_ink[i][1], g_ink[i][3]);
	}
}

static void check_plates(char const *const where, int const w, int const n)
{
	check_save_mark(where, w, n);
	int const margin = bust_layv("bar.button")[0];
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const p = &g_node[i];
		if (p->kind == BUST_UI_PLATE && !strcmp(p->role, "bar.confirm")) {
			CHECK(p->x0 >= margin, "%s: CONFIRM %d from the left side, under the margin %d", where, p->x0, margin);
		}
		if (p->kind == BUST_UI_PLATE && !strcmp(p->role, "bar.back")) {
			CHECK(p->x1 <= w - margin, "%s: BACK %d from the right side, under the margin %d", where, w - p->x1, margin);
		}
		if (p->kind != BUST_UI_PLATE || !has_ink(i)) {
			continue;
		}
		int u[4] = { 32767, 32767, -32767, -32767 }, words = 0, pal = -1;
		char text[40] = "";
		for (int k = 0; k < n; k++) {
			bust_ui_node const *const c = &g_node[k];
			if ((c->kind != BUST_UI_TEXT && c->kind != BUST_UI_ICON) || !has_ink(k) || c->parent != i) {
				continue;
			}
			/* a text across by its ink, up and down by its cell: an accent stands above the cell (ascifont.h) */
			int const b[4] = { g_ink[k][0], c->kind == BUST_UI_TEXT ? c->y0 : g_ink[k][1], g_ink[k][2], c->kind == BUST_UI_TEXT ? c->y1 : g_ink[k][3] };
			if (c->kind == BUST_UI_TEXT) {
				CHECK(b[0] >= g_ink[i][0] && b[2] <= g_ink[i][2] && b[1] >= g_ink[i][1] && b[3] <= g_ink[i][3] + 1,
					"%s: \"%s\" (%d,%d..%d,%d) out of its plate (%d,%d..%d,%d)", where, c->text, b[0], b[1], b[2], b[3], g_ink[i][0], g_ink[i][1],
					g_ink[i][2], g_ink[i][3]);
				snprintf(text, sizeof text, "%s", c->text);
				pal = c->pal;
			}
			for (int e = 0; e < 4; e++) {
				u[e] = e < 2 ? (b[e] < u[e] ? b[e] : u[e]) : (b[e] > u[e] ? b[e] : u[e]);
			}
			words++;
		}
		if (!(p->flags & BUST_UI_CENTRED) || !words) {
			continue;
		}
		/* doubled centres: within a unit is a difference of 2 */
		int const dx = (u[0] + u[2]) - (g_ink[i][0] + g_ink[i][2]), dy = (u[1] + u[3]) - (g_ink[i][1] + g_ink[i][3]);
		CHECK(dx >= -2 && dx <= 2 && dy >= -2 && dy <= 2, "%s: \"%s\" (%s) off its plate's middle by %.1f, %.1f", where, text, p->role, dx / 2.0, dy / 2.0);
		bool const pressed = !strstr(p->role, "title") && !strstr(p->role, "heading");
		/* a bar's button off (its word in the locked rows' grey: frontend_draw.c bar_button) has no target, every other one has */
		bool const off = !strncmp(p->role, "bar.", 4) && pal == 4;
		bool const hit = targeted(n, (p->x0 + p->x1) / 2, (p->y0 + p->y1) / 2);
		CHECK(!pressed || off || hit, "%s: \"%s\" (%s) has no target", where, text, p->role);
		CHECK(!off || !hit, "%s: \"%s\" (%s) is off and still has a target", where, text, p->role);
	}
}

static void check_tree(char const *const where, int const n, int const root)
{
	CHECK(root >= 0, "%s: no tree", where);
	if (root < 0) {
		return;
	}
	static bool seen[MAX];
	memset(seen, 0, sizeof seen);
	int visits = 0;
	for (int i = root; i >= 0 && visits <= n; i = bust_ui_next(g_node, root, i)) {
		CHECK(!seen[i], "%s: node %d reached twice", where, i);
		seen[i] = true;
		visits++;
	}
	CHECK(visits == n, "%s: the walk reaches %d of %d nodes", where, visits, n);
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const t = &g_node[i];
		CHECK((t->parent < 0) == (i == root), "%s: node %d (%s) parent %d", where, i, t->role, t->parent);
		CHECK(t->child < 0 || t->kind == BUST_UI_PLATE || t->kind == BUST_UI_GROUP, "%s: a %s (%s) has children", where, t->role, t->text);
		for (int c = t->child; c >= 0; c = g_node[c].next) {
			CHECK(g_node[c].parent == i, "%s: node %d is %d's child, its parent %d", where, c, i, g_node[c].parent);
		}
		if (t->row >= 0 && t->kind != BUST_UI_GROUP) {
			int const g = bust_ui_row(g_node, root, t->row);
			int up = t->parent;
			while (up >= 0 && up != g) {
				up = g_node[up].parent;
			}
			CHECK(g >= 0 && up == g, "%s: \"%s\" (%s) not under row %d's group", where, t->text, t->role, t->row);
		}
	}
	static char const *const roles[] = { "bar.confirm", "bar.back", "tabs.tab", "choices.name", "slider.track" };
	for (int k = 0; k < BUST_ARRAY_LEN(roles); k++) {
		int scan = -1;
		for (int i = 0; i < n && scan < 0; i++) {
			scan = g_node[i].kind == BUST_UI_PLATE && !strcmp(g_node[i].role, roles[k]) ? i : -1;
		}
		int const found = bust_ui_find(g_node, root, -1, BUST_UI_PLATE, roles[k]);
		CHECK((found >= 0) == (scan >= 0) && (found < 0 || !strcmp(g_node[found].role, roles[k])), "%s: find %s gives %d, a scan %d", where, roles[k],
			found, scan);
	}
}

static void check_declared(char const *const where, int const n)
{
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const t = &g_node[i];
		CHECK((t->kind != BUST_UI_PLATE && t->kind != BUST_UI_MARK) || (BUST_UI_WIDTH(t->size) && BUST_UI_HEIGHT(t->size)), "%s: a %s (%s) says no size (%s, %s)",
			where, t->kind == BUST_UI_PLATE ? "plate" : "mark", t->role, bust_ui_size_name(BUST_UI_WIDTH(t->size)), bust_ui_size_name(BUST_UI_HEIGHT(t->size)));
	}
}

/* What decides a CONTENT width: the words (and fonts) and the icons on it. */
static void content_of(bust_ui_node const *const nodes, int const i, char *const out, size_t const n)
{
	size_t at = 0;
	out[0] = 0;
	for (int c = nodes[i].child; c >= 0 && at < n; c = nodes[c].next) {
		bust_ui_node const *const o = &nodes[c];
		int const k = o->kind == BUST_UI_TEXT ? snprintf(out + at, n - at, "%d:%s|", o->font, o->text)
			: o->kind == BUST_UI_ICON ? snprintf(out + at, n - at, "i%d|", o->x1 - o->x0) : 0;
		at += k > 0 ? (size_t)k : 0;
	}
}

/* The same nodes (by key) of a page drawn at two widths: FIXED sizes equal, CONTENT widths equal where the content is. */
static void check_sizes(char const *const where, int const na, int const nb)
{
	static char kb[MAX][128];
	bust_ui_node const *const a = g_buf[0], *const b = g_buf[1];
	for (int j = 0; j < nb; j++) {
		bust_ui_key(b, j, kb[j], sizeof kb[j]);
	}
	for (int i = 0; i < na; i++) {
		bust_ui_node const *const p = &a[i];
		unsigned const sw = BUST_UI_WIDTH(p->size), sh = BUST_UI_HEIGHT(p->size);
		if ((p->kind != BUST_UI_PLATE && p->kind != BUST_UI_MARK) || (p->flags & BUST_UI_CUT) || (sw != BUST_UI_FIXED && sw != BUST_UI_CONTENT && sh != BUST_UI_FIXED)) {
			continue;
		}
		char key[128];
		bust_ui_key(a, i, key, sizeof key);
		int j = 0;
		while (j < nb && strcmp(kb[j], key)) {
			j++;
		}
		if (j == nb || (b[j].flags & BUST_UI_CUT)) {
			continue;
		}
		bust_ui_node const *const q = &b[j];
		if (q->size != p->size) {
			continue;   /* another rule decided it at the other width (a choice alone at one, a cell of the row at the other) */
		}
		bool same = sw == BUST_UI_FIXED;
		if (sw == BUST_UI_CONTENT) {
			char ca[256], cb[256];
			content_of(a, i, ca, sizeof ca);
			content_of(b, j, cb, sizeof cb);
			same = !strcmp(ca, cb);
		}
		CHECK(!same || p->x1 - p->x0 == q->x1 - q->x0, "%s: %s (%s wide) %d wide at one width, %d at the other", where, key, bust_ui_size_name(sw), p->x1 - p->x0,
			q->x1 - q->x0);
		CHECK(sh != BUST_UI_FIXED || p->y1 - p->y0 == q->y1 - q->y0, "%s: %s (fixed high) %d high at one width, %d at the other", where, key, p->y1 - p->y0,
			q->y1 - q->y0);
	}
}

/* The styled pages in a frame too low for their rows, the cursor walked down and back up over the ticks: the list scrolls,
 * so its rows are drawn from their kept drawings at another y (script/ui_style.h). The drawings made; the styles' check is
 * main's. */
static int scrolled(bust_assets *const a, bust_mods *const m, bust_records *const rec)
{
	static char const *const pages[] = { "sound", "game" };
	static bust_option_page pg;
	static bust_fe_art art;
	bust_renderer *const r = bust_gfx_create(512, 128);
	bust_fe_art_load(&art, a, r, true);
	int drawn = 0, moved = 0, styled = 0;
	u32 ticks = 0;
	for (int p = 0; p < BUST_ARRAY_LEN(pages); p++) {
		if (!bust_option_page_open(&pg, pages[p], m, rec)) {
			continue;
		}
		styled += pg.look.style[0] != 0;   /* the looks come with the disc's content: without it the plain list */
		int last_y[64];   /* each row's first whole text, the draw before */
		memset(last_y, -1, sizeof last_y);
		for (int step = 0; step < 2 * pg.count; step++) {
			pg.cursor = step < pg.count ? step : 2 * pg.count - 1 - step;
			for (int k = 0; k < 8; k++, drawn++) {
				int n = 0, y[64];
				memset(y, -1, sizeof y);
				bust_ui_record(g_buf[0], MAX, &n);
				bust_hit_begin();
				bust_gfx_begin(r, 0);
				bust_option_page_draw_art(&pg, r, &art, ++ticks);
				bust_gfx_end(r);
				bust_ui_record(NULL, 0, NULL);
				for (int i = n - 1; i >= 0; i--) {
					bust_ui_node const *const d = &g_buf[0][i];
					if (d->kind == BUST_UI_TEXT && d->row >= 0 && d->row < 64 && !(d->flags & BUST_UI_CUT)) {
						y[d->row] = d->y0;
					}
				}
				for (int row = 0; row < 64; row++) {
					moved += y[row] >= 0 && last_y[row] >= 0 && y[row] != last_y[row];
				}
				memcpy(last_y, y, sizeof y);
			}
		}
		bust_option_page_abandon(&pg);
	}
	CHECK(!styled || moved > 0, "a styled list scrolls in a low frame");
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
	return drawn;
}

/* SOUND with a sound playing and the cursor on its row: the legend's lit button pulses with the menus' clock, which its style
 * asks for (bust.ui.tick), so the row is drawn by its function on every draw and two ticks half a pulse apart differ; with
 * nothing playing the row is drawn from what was kept, the same at both. */
static int pulsing(bust_assets *const a, bust_mods *const m, bust_records *const rec)
{
	static bust_option_page pg;
	static bust_fe_art art;
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_fe_art_load(&art, a, r, true);
	int drawn = 0;
	/* SOUND's look (and its style) comes with the disc's content: without it the plain list, no legend */
	bool const opened = bust_option_page_open(&pg, "sound", m, rec);
	if (opened && !pg.look.style[0]) {
		bust_option_page_abandon(&pg);
	} else if (opened) {
		for (int i = 0; i < pg.count; i++) {
			if (pg.rows[i].pick) {
				pg.cursor = i;
				break;
			}
		}
		/* the legend's plates' pixels at two ticks half a pulse apart, with nothing playing and with a sound playing */
		u64 sum[2][2] = { { 0, 0 }, { 0, 0 } };
		for (int playing = 0; playing < 2; playing++) {
			pg.testing = playing != 0;
			for (int k = 0; k < 2; k++, drawn++) {
				int n = 0;
				bust_ui_record(g_buf[0], MAX, &n);
				bust_hit_begin();
				bust_gfx_begin(r, 0);
				bust_option_page_draw_art(&pg, r, &art, k ? 31u : 0u);
				bust_gfx_end(r);
				bust_ui_record(NULL, 0, NULL);
				u32 const *const px = bust_gfx_pixels(r);
				int const w = bust_gfx_pixel_width(r), h = bust_gfx_pixel_height(r);
				for (int i = 0; i < n; i++) {
					bust_ui_node const *const d = &g_buf[0][i];
					if (d->kind != BUST_UI_PLATE || strncmp(d->role, "legend.", 7)) {
						continue;
					}
					for (int y = d->y0 < 0 ? 0 : d->y0; y < d->y1 && y < h; y++) {
						for (int x = d->x0 < 0 ? 0 : d->x0; x < d->x1 && x < w; x++) {
							sum[playing][k] += px[y * w + x] & 0xffu;
						}
					}
				}
			}
		}
		/* the animated background shows at a plate's rim: a still legend moves by a hundredth, a pulsing one by a quarter */
		u64 const still = sum[0][0] > sum[0][1] ? sum[0][0] - sum[0][1] : sum[0][1] - sum[0][0];
		u64 const pulse = sum[1][0] > sum[1][1] ? sum[1][0] - sum[1][1] : sum[1][1] - sum[1][0];
		CHECK(sum[0][0] > 0 && still * 20 < sum[0][0], "the legend is still with nothing playing (%llu of %llu)", (unsigned long long)still, (unsigned long long)sum[0][0]);
		CHECK(pulse * 10 > sum[1][0], "the legend pulses while a sound plays (%llu of %llu)", (unsigned long long)pulse, (unsigned long long)sum[1][0]);
		pg.testing = false;
		bust_option_page_abandon(&pg);
	}
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
	return drawn;
}

/* The input a drawing is made for: a touch screen's (no button icons) or a pad's. */
static void use_input(bust_settings *const s, bool const touch)
{
	bust_settings_set_has_touch(s, touch);
	bust_padicons_set_hand(false, NULL, touch);
	bust_icons_scheme const sc = bust_padicons_resolve_now(s);
	bust_padicons_set_scheme(&sc);
}

/* The language (0..4: E F G I S) and its translations. */
static void use_lang(int const l)
{
	bust_lang_set(l);
	bust_tr_reload(bust_content_engine_scripts());
}

/* A drawing checked on its own: the first width's buffers, no fonts seen yet. */
static void single_drawing(void)
{
	g_v = 0;
	g_role = g_roles_at[0];
	g_count_at[0] = 0;
	g_node = g_buf[0];
	g_ink = g_inkbuf[0];
}

enum { TITLE_EDGE = 8 };   /* a title keeps this far from the frame's sides */

/* The title drawn whole (its closing ? or ! may be left off where the title letters lack it) and clear of the frame's sides. */
static void check_title(char const *const where, int const w, int const n, char const *const want)
{
	int found = 0;
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const d = &g_node[i];
		if (d->kind != BUST_UI_TEXT || strcmp(d->role, "title")) {
			continue;
		}
		found++;
		size_t const wl = strlen(want), dl = strlen(d->text);
		bool const whole = !strcmp(d->text, want) || (dl + 1 == wl && !strncmp(d->text, want, dl) && (want[dl] == '?' || want[dl] == '!'));
		CHECK(whole, "%s: the title \"%s\" drawn whole (drawn \"%s\")", where, want, d->text);
		CHECK(d->x0 >= TITLE_EDGE && d->x1 <= w - TITLE_EDGE, "%s: the title \"%s\" at %d..%d, within %d of a side of %d", where, d->text, d->x0, d->x1,
			TITLE_EDGE, w);
	}
	CHECK(found == 1, "%s: one title (%d)", where, found);
}

/* Whether two boxes (x0 y0 x1 y1) share a pixel. */
/* The SHADERS page's BENCHMARK screen (app/shader_test.h) at each stage, at each width and language: every line whole (its
 * row's lines, wrapped, joined with a space are the line's text), no text over another or over the progress bar's target,
 * nothing past the frame, the numbers written as numbers; the plates' and the fonts' checks as for a page. */
static int benchmark_screen(bust_assets *const a, bust_settings *const s)
{
	static char const *const lines[][3] = {
		{ "shader_test.loading", "shader_test.progress", NULL }, { "shader_test.without", "shader_test.progress", NULL },
		{ "shader_test.compiling", "shader_test.progress", NULL }, { "shader_test.with", "shader_test.progress", NULL },
		{ "shader_test.with_label", "shader_test.without_label", "shader_test.slow" }, { "shader_test.failed", "shader_test.ok", NULL },
	};
	static struct { int w; bool touch; } const size[] = { { 342, false }, { 512, false }, { 575, true }, { 683, false } };
	static char const *const lang = "EFGIS";
	static bust_fe_art art;
	int drawn = 0;
	for (int z = 0; z < BUST_ARRAY_LEN(size); z++) {
		bust_renderer *const r = bust_gfx_create(size[z].w, 256);
		bust_fe_art_load(&art, a, r, true);
		use_input(s, size[z].touch);
		for (int l = 0; l < 5; l++) {
			use_lang(l);
			for (int stage = BUST_STEST_LOADING; stage <= BUST_STEST_FAILED; stage++) {
				bust_shader_test t;
				bust_shader_test_open(&t);
				bust_shader_test_progress(&t, stage, 500);
				if (stage == BUST_STEST_DONE) {
					bust_shader_test_result(&t, 58, 144, true);
				} else if (stage == BUST_STEST_FAILED) {
					bust_shader_test_fail(&t);
				}
				int root;
				single_drawing();
				int const n = bust_ui_probe_shader_test(&t, r, &art, g_node, MAX, g_ink, &root);
				char where[96], shown[600] = "";
				snprintf(where, sizeof where, "%dx256%s %c the benchmark's screen, stage %d", size[z].w, size[z].touch ? " touch" : "", lang[l], stage);
				if (!bust_ascifont_ready(&art.font)) {   /* no disc art: the plain text draws it (bust_shader_test_draw), not recorded */
					CHECK(!t.drawn_art, "%s: without the disc's art the plain text draws it", where);
					continue;
				}
				check_fonts(where, n);
				check_plates(where, size[z].w, n);
				check_title(where, size[z].w, n, bust_tr(bust_text("shader_test.title")));
				drawn++;
				int values = 0;
				for (int i = 0; i < n; i++) {
					bust_ui_node const *const d = &g_node[i];
					if (d->kind != BUST_UI_TEXT || !has_ink(i)) {
						continue;
					}
					CHECK(g_ink[i][0] >= 0 && g_ink[i][1] >= 0 && g_ink[i][2] <= size[z].w && g_ink[i][3] <= 256, "%s: \"%s\" inside the frame", where, d->text);
					for (int j = 0; j < n; j++) {
						bust_ui_node const *const e = &g_node[j];
						if (j > i && e->kind == BUST_UI_TEXT && has_ink(j)) {
							CHECK(!boxes_meet(g_ink[i], g_ink[j]), "%s: \"%s\" and \"%s\" apart", where, d->text, e->text);
						}
						if (e->kind == BUST_UI_TARGET && !strcmp(e->role, "hit.slider")) {
							s16 const bar[4] = { e->x0, e->y0, e->x1, e->y1 };
							CHECK(!boxes_meet(g_ink[i], bar), "%s: \"%s\" clear of the progress bar", where, d->text);
						}
					}
					if (!strcmp(d->role, "value")) {
						values++;
						CHECK(d->text[0] >= '0' && d->text[0] <= '9', "%s: the value \"%s\" a number", where, d->text);
					}
					if (!strcmp(d->role, "label") || !strcmp(d->role, "value")) {
						size_t const at = strlen(shown);
						snprintf(shown + at, sizeof shown - at, "%s%s", at ? " " : "", d->text);
					}
				}
				CHECK(values == (stage == BUST_STEST_DONE ? 2 : stage == BUST_STEST_FAILED ? 0 : 1), "%s: %d values", where, values);
				for (int k = 0; k < 3 && lines[stage][k]; k++) {
					char const *const want = bust_tr(bust_text(lines[stage][k]));
					CHECK(strstr(shown, want) != NULL, "%s: \"%s\" drawn whole (shown: %s)", where, want, shown);
				}
			}
		}
		bust_fe_art_free(&art, r);
		bust_gfx_destroy(r);
	}
	use_lang(0);
	return drawn;
}

/* The SHADERS page's question before a BENCHMARK (option_page.h BUST_PAGE_ASK_BENCHMARK), at each width and language: its
 * title whole and clear of the sides, its paragraph and CONTINUE? whole (their wrapped lines joined), a paragraph's lines
 * evenly spaced, no text over another. */
static int benchmark_question(bust_assets *const a, bust_settings *const s, bust_mods *const m, bust_records *const rec)
{
	static char const *const lines[] = { "shader_test.ask_text", "shader_test.ask_continue" };
	static struct { int w; bool touch; } const size[] = { { 342, false }, { 512, false }, { 575, true }, { 683, false } };
	static char const *const lang = "EFGIS";
	static bust_fe_art art;
	static bust_option_page pg;
	int drawn = 0;
	for (int z = 0; z < BUST_ARRAY_LEN(size); z++) {
		bust_renderer *const r = bust_gfx_create(size[z].w, 256);
		bust_fe_art_load(&art, a, r, true);
		use_input(s, size[z].touch);
		for (int l = 0; l < 5; l++) {
			use_lang(l);
			if (!bust_option_page_open(&pg, "shaders", m, rec)) {
				CHECK(false, "shaders opens");
				continue;
			}
			pg.asking = true;
			pg.ask_kind = BUST_PAGE_ASK_BENCHMARK;
			pg.sub = 0;
			int root;
			single_drawing();
			int const n = bust_ui_probe_page(&pg, r, &art, g_node, MAX, g_ink, &root);
			char where[96], shown[600] = "";
			snprintf(where, sizeof where, "%dx256%s %c the benchmark's question", size[z].w, size[z].touch ? " touch" : "", lang[l]);
			if (!bust_ascifont_ready(&art.font)) {   /* no disc art: the page's plain text asks it */
				bust_option_page_abandon(&pg);
				continue;
			}
			check_fonts(where, n);
			check_plates(where, size[z].w, n);
			check_title(where, size[z].w, n, bust_tr(bust_text("shader_test.title")));
			drawn++;
			for (int i = 0; i < n; i++) {
				bust_ui_node const *const d = &g_node[i];
				if (d->kind != BUST_UI_TEXT || !has_ink(i)) {
					continue;
				}
				for (int j = i + 1; j < n; j++) {
					if (g_node[j].kind == BUST_UI_TEXT && has_ink(j)) {
						CHECK(!boxes_meet(g_ink[i], g_ink[j]), "%s: \"%s\" and \"%s\" apart", where, d->text, g_node[j].text);
					}
				}
				if (!strcmp(d->role, "label")) {
					size_t const at = strlen(shown);
					snprintf(shown + at, sizeof shown - at, "%s%s", at ? " " : "", d->text);
				}
			}
			for (int k = 0; k < BUST_ARRAY_LEN(lines); k++) {
				char const *const want = bust_tr(bust_text(lines[k]));
				CHECK(strstr(shown, want) != NULL, "%s: \"%s\" drawn whole (shown: %s)", where, want, shown);
			}
			/* a row's lines one pitch apart, the same pitch all down the paragraph */
			for (int row = 0; row < 8; row++) {
				int prev = -1, step = -1;
				for (int i = 0; i < n; i++) {
					bust_ui_node const *const d = &g_node[i];
					if (d->kind != BUST_UI_TEXT || strcmp(d->role, "label") || d->row != row) {
						continue;
					}
					if (prev >= 0) {
						CHECK(step < 0 || d->y0 - prev == step, "%s: row %d's lines %d apart, then %d", where, row, step, d->y0 - prev);
						step = d->y0 - prev;
					}
					prev = d->y0;
				}
			}
			bust_option_page_abandon(&pg);
		}
		bust_fe_art_free(&art, r);
		bust_gfx_destroy(r);
	}
	use_lang(0);
	return drawn;
}

/* The NETWORK screen's friends pages (app/netplay.h): the ways with three friends (one there) and a request waiting, a
 * friend's page, adding (two recent players), this device's code, a request, an invitation each way, a friend code typed;
 * names of the longest, at each width and language: the title whole, every text inside the frame and clear of the others,
 * the fonts' and the plates' checks as for a page. */
static int network_screens(bust_assets *const a, bust_settings *const s)
{
	static struct { int w; bool touch; } const size[] = { { 342, false }, { 512, false }, { 575, true }, { 683, false } };
	static bust_np_screen const screens[] = { BUST_NP_MENU, BUST_NP_FRIEND, BUST_NP_ADD, BUST_NP_MY_CODE, BUST_NP_QR, BUST_NP_REQUEST, BUST_NP_INVITED,
		BUST_NP_INVITING };
	static char const *const lang = "EFGIS";
	static bust_fe_art art;
	static bust_netplay np;
	int drawn = 0;
	for (int z = 0; z < BUST_ARRAY_LEN(size); z++) {
		bust_renderer *const r = bust_gfx_create(size[z].w, 256);
		bust_fe_art_load(&art, a, r, true);
		use_input(s, size[z].touch);
		for (int l = 0; l < 5; l++) {
			use_lang(l);
			for (int k = 0; k < BUST_ARRAY_LEN(screens); k++) {
				memset(&np, 0, sizeof np);
				np.identity_on = bust_net_identity_new(&np.identity);
				np.bt_state = BUST_BT_ABSENT;
				np.bt_state_at = ~0ull >> 1;
				np.pr.id = np.identity;
				np.pr.on = true;
				np.pr.inviting = np.pr.invited = -1;
				bust_friend_code(np.identity.pub, np.pr.code);
				static char const *const names[] = { "WWWWWWWWWWWWWWW", "MMMMMMMMMMMMMMM", "AB" };
				for (int f = 0; f < 3; f++) {
					bust_net_identity other;
					bust_net_identity_new(&other);
					memcpy(np.friends[f].pub, other.pub, 32);
					snprintf(np.friends[f].name, sizeof np.friends[f].name, "%s", names[f]);
					bust_presence_add(&np.pr, other.pub, names[f]);
					if (f < 2) {
						memcpy(np.recents.e[f].key, other.pub, 32);
						np.recents.e[f].key[0] ^= 1;   /* not friends */
						snprintf(np.recents.e[f].name, sizeof np.recents.e[f].name, "%s", names[f]);
					}
				}
				np.friend_count = 3;
				np.recents.count = 2;
				np.pr.now = 1000000;
				np.pr.f[0].heard = 999000;   /* there */
				np.pr.req_count = 1;
				snprintf(np.pr.req[0].name, sizeof np.pr.req[0].name, "%s", names[0]);
				if (screens[k] == BUST_NP_INVITED) {
					np.pr.invited = 0;
				} else if (screens[k] == BUST_NP_INVITING) {
					np.pr.inviting = 0;
				}
				np.open = true;
				np.screen = screens[k];
				np.friend_sel = 0;
				int root;
				single_drawing();
				int const n = bust_ui_probe_netplay(&np, r, &art, g_node, MAX, g_ink, &root);
				char where[96];
				snprintf(where, sizeof where, "%dx256%s %c the NETWORK screen %d", size[z].w, size[z].touch ? " touch" : "", lang[l], (int)screens[k]);
				if (!bust_ascifont_ready(&art.font)) {
					continue;
				}
				check_fonts(where, n);
				check_plates(where, size[z].w, n);
				char rows[BUST_NP_ROWS][64], title[64];
				int cursor;
				bust_netplay_rows(&np, rows, BUST_NP_ROWS, &cursor, title, sizeof title);
				check_title(where, size[z].w, n, bust_tr(title));
				drawn++;
				int qr = -1;
				for (int i = 0; i < n; i++) {
					qr = g_node[i].kind == BUST_UI_MARK && !strcmp(g_node[i].role, "qr") ? i : qr;
				}
				if (screens[k] == BUST_NP_QR) {
					CHECK(qr >= 0, "%s: the link's QR code drawn", where);
					if (qr >= 0) {
						bust_ui_node const *const q = &g_node[qr];
						CHECK(q->x0 >= 0 && q->y0 >= 0 && q->x1 <= size[z].w && q->y1 <= 256 && q->x1 - q->x0 == q->y1 - q->y0 && q->x1 - q->x0 >= 37,
							"%s: the QR code square, whole, at least a pixel a module (%d,%d..%d,%d)", where, q->x0, q->y0, q->x1, q->y1);
					}
				} else {
					CHECK(qr < 0, "%s: no QR code", where);
				}
				for (int i = 0; i < n; i++) {
					bust_ui_node const *const d = &g_node[i];
					if (d->kind != BUST_UI_TEXT || !has_ink(i)) {
						continue;
					}
					if (qr >= 0) {
						s16 const qb[4] = { g_node[qr].x0, g_node[qr].y0, g_node[qr].x1, g_node[qr].y1 };
						CHECK(!boxes_meet(g_ink[i], qb), "%s: \"%s\" clear of the QR code", where, d->text);
					}
					CHECK(g_ink[i][0] >= 0 && g_ink[i][1] >= 0 && g_ink[i][2] <= size[z].w && g_ink[i][3] <= 256, "%s: \"%s\" inside the frame", where, d->text);
					for (int j = i + 1; j < n; j++) {
						if (g_node[j].kind == BUST_UI_TEXT && has_ink(j)) {
							CHECK(!boxes_meet(g_ink[i], g_ink[j]), "%s: \"%s\" and \"%s\" apart", where, d->text, g_node[j].text);
						}
					}
				}
			}
		}
		bust_fe_art_free(&art, r);
		bust_gfx_destroy(r);
	}
	use_lang(0);
	return drawn;
}

/* RETROACHIEVEMENTS' sample (app/cheevos_page.h): a client whose canned server gives a set of 24 achievements with titles
 * past a label's length, every fifth earned, every seventh on memory nobody serves. */
static bust_cheevos *g_sample;

static void sample_sent(void *ctx, u32 const id, bust_cheevos_request const *const req)
{
	(void)ctx;
	static char set[12000];
	char const *const q = req->post ? req->post : req->url;
	char const *body = "{\"Success\":true}";
	if (strstr(q, "r=login2")) {
		body = "{\"Success\":true,\"User\":\"A Player Of Twenty Letters\",\"AvatarUrl\":\"http://server/UserPic/P.png\",\"Token\":\"T\",\"Score\":0,"
			"\"SoftcoreScore\":0,\"Messages\":0}";
	} else if (strstr(q, "r=startsession")) {
		body = "{\"Success\":true,\"Unlocks\":[{\"ID\":500,\"When\":1367266583},{\"ID\":505,\"When\":1367266583},{\"ID\":510,\"When\":1367266583},"
			"{\"ID\":515,\"When\":1367266583},{\"ID\":520,\"When\":1367266583}],\"ServerNow\":1367266600}";
	} else if (strstr(q, "r=achievementsets")) {
		int n = snprintf(set, sizeof set, "{\"Success\":true,\"GameId\":4242,\"Title\":\"Sample\",\"ConsoleId\":12,\"ImageIconUrl\":\"http://server/Images/1.png\","
			"\"RichPresenceGameId\":4242,\"RichPresencePatch\":\"\",\"Sets\":[{\"AchievementSetId\":1,\"GameId\":4242,\"Title\":null,"
			"\"Type\":\"core\",\"ImageIconUrl\":\"http://server/Images/1.png\",\"Achievements\":[");
		for (int i = 0; i < 24; i++) {
			n += snprintf(set + n, sizeof set - (size_t)n, "%s{\"ID\":%d,\"Title\":\"Worth Much More Than A Row Can Hold: Number %d\","
				"\"Description\":\"What to do for it, in a sentence of the usual length for these.\",\"Flags\":3,\"Points\":10,\"MemAddr\":\"0xH0615%s=99\","
				"\"Author\":\"A\",\"BadgeName\":\"00001\",\"Created\":1367266583,\"Modified\":1376929305}", i ? "," : "", 500 + i, i,
				i % 7 == 6 ? "70" : "60");
		}
		snprintf(set + n, sizeof set - (size_t)n, "],\"Leaderboards\":[]}]}");
		body = set;
	}
	bust_cheevos_answer(g_sample, id, 200, body, strlen(body));
}

static bust_cheevos *sample_set(void)
{
	g_sample = bust_cheevos_open("0", "Test", sample_sent, NULL);
	if (!g_sample) {
		return NULL;
	}
	bust_cheevos_login_password(g_sample, "Player", "secret");
	bust_cheevos_map(g_sample, 0x80061560u, 1);
	bust_cheevos_load(g_sample, "0123456789abcdef0123456789abcdef");
	bust_cheevos_achievement list[32];
	int earned = 0, off = 0;
	int const n = bust_cheevos_loaded(g_sample) ? bust_cheevos_achievements(g_sample, list, 32) : 0;
	for (int i = 0; i < n; i++) {
		earned += list[i].unlocked;
		off += list[i].unsupported;
	}
	CHECK(n == 24 && earned == 5 && off == 3, "the sample set: %d achievements, %d earned, %d off", n, earned, off);
	return g_sample;
}

/* A pack of a boot file's name (NULL: none), this content version and one more entry (NULL: none): what GAME DATA lists. */
static bool sample_pack(char const *const dir, char const *const file, char const *const exe, char const *const more)
{
	char path[256], name[64], v[64];
	snprintf(path, sizeof path, "%s/%s", dir, file);
	bust_pack_writer *const w = bust_pack_writer_create(path);
	if (!w) {
		return false;
	}
	bool ok = true;
	if (exe) {
		snprintf(name, sizeof name, "file/%s", exe);
		ok = bust_pack_writer_add(w, name, BUST_PACK_DATA, (u8 const *)"", 0, false);
	}
	int const n = snprintf(v, sizeof v, "[content]\nversion = %d\n", bust_content_version());
	ok = ok && bust_pack_writer_add(w, "content/version.bdat", BUST_PACK_DATA, (u8 const *)v, (size_t)n, true);
	ok = ok && (!more || bust_pack_writer_add(w, more, BUST_PACK_DATA, (u8 const *)"test", 4, false));
	return bust_pack_writer_finish(w) && ok;
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n");
		return 0;
	}
	bust_style_set_check(true);
	bust_shaders_scan();
	static char const *const pages[] = { "sound", "game", "system", "controls", "cheats", "shaders", BUST_CHEEVOS_PAGE, BUST_PACKS_PAGE };
	/* GAME DATA's table: two editions (one played), a modded pack and a mod alone; its second variant has no pack at all,
	 * its third is a system without the import (the question's other words) */
	char packs_dir[128], packs_none[160], cmd[512];
	snprintf(packs_dir, sizeof packs_dir, "/tmp/bust_test_ui_layout_%d", (int)getpid());
	snprintf(packs_none, sizeof packs_none, "%s/none", packs_dir);
	snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", packs_dir, packs_dir);
	CHECK(system(cmd) == 0 && sample_pack(packs_dir, "a.bustpak", bust_region_exe_name(BUST_REGION_PAL), NULL)
		&& sample_pack(packs_dir, "b.bustpak", bust_region_exe_name(BUST_REGION_NTSC_U), "mod/sample/scripts/a.lua")
		&& sample_pack(packs_dir, "c.bustpak", NULL, "mod/sample/textures/a.png"), "the sample packs");
	/* a chosen folder: a pack without a mod and one with (ORIGINAL and MODS), beside a copy of an imported one (left out) */
	char packs_folder[160];
	snprintf(packs_folder, sizeof packs_folder, "%s/folder", packs_dir);
	snprintf(cmd, sizeof cmd, "mkdir -p %s", packs_folder);
	CHECK(system(cmd) == 0 && sample_pack(packs_folder, "a.bustpak", bust_region_exe_name(BUST_REGION_PAL), NULL)
		&& sample_pack(packs_folder, "d.bustpak", bust_region_exe_name(BUST_REGION_JA), NULL)
		&& sample_pack(packs_folder, "e.bustpak", bust_region_exe_name(BUST_REGION_JA), "mod/night/textures/a.png"), "the chosen folder's packs");
	setenv("BUST_PACKS_EXTRA", "", 1);
	snprintf(cmd, sizeof cmd, "%s/a.bustpak", packs_dir);
	bust_packs_set_loaded(cmd);
	bust_cheevos *const ra = sample_set();   /* RETROACHIEVEMENTS with a set of long titles; without one in its second variant */
#if defined(BUST_CHEEVOS)
	CHECK(ra != NULL, "the sample set loads");
#endif
	/* a pass draws each page at its widths side by side; the first pass's two are compared */
	/* a pass draws each page at its widths side by side and compares them: 480, where GAME's style starts, with 683, past the
	 * list's widest; 342 is the plain lists' narrowest, 575 a phone's; 512 and 678 are a 480 x 272 screen's under 4:3 and
	 * filled, with the rows of a machine of one graphics set (settings.h bust_settings_set_fixed_set) */
	static struct { int w[2]; bool touch, fixed; } const size[] = { { { 342, 0 }, false, false }, { { 575, 0 }, true, false },
		{ { 480, 683 }, false, false }, { { 512, 678 }, false, true } };
	static char const *const lang = "EFGIS";
	bust_settings *const s = bust_settings_create();
	bust_mods m;
	bust_records rec;
	bust_mods_default(&m);
	memset(&rec, 0, sizeof rec);
	bust_page_values_set_settings(s);
	static bust_option_page pg;
	static bust_fe_art art[2];
	int drawn = 0;
	int effect = -1;   /* a scene effect with parameters: its rows show on SHADERS while it is chosen */
	for (int i = 0; i < bust_shaders_count() && effect < 0; i++) {
		if (bust_shaders_get(i)->params > 0) {
			effect = i;
		}
	}
	for (int z = 0; z < BUST_ARRAY_LEN(size); z++) {
		int const widths = size[z].w[1] ? 2 : 1;
		bust_renderer *r[2] = { NULL, NULL };
		for (int v = 0; v < widths; v++) {
			r[v] = bust_gfx_create(size[z].w[v], 256);
			bust_fe_art_load(&art[v], a, r[v], true);
		}
		use_input(s, size[z].touch);
		bust_settings_set_fixed_set(s, size[z].fixed);
		bust_settings_set_clock(s, size[z].fixed ? 222 : 0, size[z].fixed ? 333 : 0);   /* under the round's clock: FRAME RATE's longer help */
		for (int l = 0; l < 5; l++) {
			use_lang(l);
			for (int p = 0; p < BUST_ARRAY_LEN(pages); p++) {
				g_count_at[0] = g_count_at[1] = 0;
				bool const cheevos = !strcmp(pages[p], BUST_CHEEVOS_PAGE);
				bool const packs = !strcmp(pages[p], BUST_PACKS_PAGE);
				/* RETROACHIEVEMENTS: the set; no login (the fields); the set with what stands in the way; the set asked for */
				for (int variant = 0; variant < (cheevos ? 4 : packs ? 3 : !strcmp(pages[p], "shaders") && effect >= 0 ? 2 : 1); variant++) {
					if (cheevos) {
						bust_cheevos_page_bind_client(variant == 1 ? NULL : ra, variant == 3 ? BUST_CHEEVOS_APP_LOADING : BUST_CHEEVOS_APP_READY);
						bust_cheevos_page_note(variant == 2 ? "A CHEAT OR HANDICAP IS ON" : NULL);
					} else if (packs) {
						setenv("BUST_PACKS_DIR", variant == 1 ? packs_none : packs_dir, 1);
						bust_packs_page_set_folder(variant == 0 ? "A FOLDER OF A LONG NAME" : NULL);
						if (variant == 0) {
							setenv("BUST_PACKS_FOLDER", packs_folder, 1);
						} else {
							setenv("BUST_PACKS_FOLDER", "", 1);   /* none, whatever the data directory holds */
						}
						bust_packs_page_set_system(variant != 2, variant != 2, variant == 2, variant == 1, true);
					} else if (variant) {
						bust_shaders_choose(effect);
					}
					if (!bust_option_page_open(&pg, pages[p], &m, &rec)) {
						CHECK(false, "%s opens", pages[p]);
						continue;
					}
					for (int tab = 0; tab < (pg.tab_count ? pg.tab_count : 1); tab++) {
						if (pg.tab_count) {
							bust_option_page_tab(&pg, tab);
						}
						for (int c = 0; c < pg.count; c++) {
							pg.cursor = c;
							int count[2] = { 0, 0 };
							char where[96];
							for (int v = 0; v < widths; v++) {
								int root;
								g_v = v;
								g_role = g_roles_at[v];
								g_node = g_buf[v];
								g_ink = g_inkbuf[v];
								count[v] = bust_ui_probe_page(&pg, r[v], &art[v], g_node, MAX, g_ink, &root);
								snprintf(where, sizeof where, "%dx256%s %c %s%s %s row %d", size[z].w[v], size[z].touch ? " touch" : "", lang[l], pages[p],
									variant ? " (a variant)" : "", pg.tab_count ? pg.tabs[tab] : "-", c);
								check_fonts(where, count[v]);
								check_plates(where, size[z].w[v], count[v]);
								check_tree(where, count[v], root);
								check_declared(where, count[v]);
								drawn++;
							}
							if (widths == 2) {
								check_sizes(where, count[0], count[1]);
							}
						}
					}
					bust_option_page_abandon(&pg);
					if (cheevos) {
						bust_cheevos_page_note(NULL);
						bust_cheevos_page_bind_client(NULL, BUST_CHEEVOS_APP_OFF);
					} else if (packs) {
						bust_packs_page_set_folder(NULL);
						bust_packs_page_set_system(true, true, false, true, true);
						setenv("BUST_PACKS_FOLDER", "", 1);   /* none, whatever the data directory holds */
					} else if (variant) {
						bust_shaders_choose_off(BUST_SHADER_SCENE);
					}
				}
			}
		}
		for (int v = 0; v < widths; v++) {
			bust_fe_art_free(&art[v], r[v]);
			bust_gfx_destroy(r[v]);
		}
	}
	bust_settings_set_fixed_set(s, false);   /* the screens below are a desktop's */
	bust_settings_set_clock(s, 0, 0);
	use_lang(0);
	drawn += scrolled(a, &m, &rec);
	drawn += pulsing(a, &m, &rec);
	drawn += benchmark_screen(a, s);
	drawn += benchmark_question(a, s, &m, &rec);
	drawn += network_screens(a, s);
	CHECK(bust_style_ready("game") && bust_style_ready("original"), "a row drawn from its kept drawing is its function's");
	snprintf(cmd, sizeof cmd, "rm -rf %s", packs_dir);
	CHECK(system(cmd) == 0, "the sample packs removed");
	bust_page_values_set_settings(NULL);
	bust_cheevos_close(ra);
	bust_settings_destroy(s);
	bust_assets_close(a);
	printf("%d drawings; %d failures\n%s\n", drawn, failures, failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
