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
 *    of the above and with the styled lists scrolling in a low frame; the legend pulses while a sound plays. */
#include <stdio.h>
#include <string.h>

#include "../src/app/hit.h"
#include "../src/app/pad_icons.h"
#include "../src/app/page_values.h"
#include "../src/app/shaders.h"
#include "../src/app/translate.h"
#include "../src/app/ui_probe.h"
#include "../src/format/lang.h"
#include "../src/script/content.h"
#include "../src/script/layout.h"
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
		if (t->kind != BUST_UI_TEXT || (t->flags & BUST_UI_CUT)) {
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

static void check_plates(char const *const where, int const w, int const n)
{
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
		int u[4] = { 32767, 32767, -32767, -32767 }, words = 0;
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
		CHECK(!pressed || targeted(n, (p->x0 + p->x1) / 2, (p->y0 + p->y1) / 2), "%s: \"%s\" (%s) has no target", where, text, p->role);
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
	bust_fe_art_load(&art, a, r);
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
	bust_fe_art_load(&art, a, r);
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

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n");
		return 0;
	}
	bust_style_set_check(true);
	bust_shaders_scan();
	static char const *const pages[] = { "sound", "game", "system", "controls", "cheats", "shaders" };
	/* a pass draws each page at its widths side by side; the first pass's two are compared */
	/* a pass draws each page at its widths side by side and compares them: 480, where GAME's style starts, with 683, past the
	 * list's widest; 342 is the plain lists' narrowest, 575 a phone's */
	static struct { int w[2]; bool touch; } const size[] = { { { 342, 0 }, false }, { { 575, 0 }, true }, { { 480, 683 }, false } };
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
			bust_fe_art_load(&art[v], a, r[v]);
		}
		bust_settings_set_has_touch(s, size[z].touch);
		bust_padicons_set_hand(false, NULL, size[z].touch);
		bust_icons_scheme const sc = bust_padicons_resolve_now(s);
		bust_padicons_set_scheme(&sc);
		for (int l = 0; l < 5; l++) {
			bust_lang_set(l);
			bust_tr_reload(bust_content_engine_scripts());
			for (int p = 0; p < BUST_ARRAY_LEN(pages); p++) {
				g_count_at[0] = g_count_at[1] = 0;
				for (int variant = 0; variant < (!strcmp(pages[p], "shaders") && effect >= 0 ? 2 : 1); variant++) {
					if (variant) {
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
									variant ? " (an effect)" : "", pg.tab_count ? pg.tabs[tab] : "-", c);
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
					if (variant) {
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
	bust_lang_set(0);
	bust_tr_reload(bust_content_engine_scripts());
	drawn += scrolled(a, &m, &rec);
	drawn += pulsing(a, &m, &rec);
	CHECK(bust_style_ready("game") && bust_style_ready("original"), "a row drawn from its kept drawing is its function's");
	bust_page_values_set_settings(NULL);
	bust_settings_destroy(s);
	printf("%d drawings; %d failures\n%s\n", drawn, failures, failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
