/* ui_probe.c — see ui_probe.h. */
#include "ui_probe.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../format/lang.h"
#include "../script/content.h"
#include "hit.h"
#include "pad_icons.h"
#include "page_values.h"
#include "translate.h"

/* What a probe draws: a settings page, or the BENCHMARK's screen over one. */
typedef void (*probe_draw_fn)(void *what, bust_renderer *r, bust_fe_art const *art);
static void draw_page(void *const what, bust_renderer *const r, bust_fe_art const *const art) { bust_option_page_draw_art(what, r, art, 0); }
static void draw_shader_test(void *const what, bust_renderer *const r, bust_fe_art const *const art) { bust_shader_test_draw_art(what, r, art, 0); }
static void draw_netplay(void *const what, bust_renderer *const r, bust_fe_art const *const art) { bust_netplay_draw_art(what, r, art, 0); }

static void draw_once(probe_draw_fn const fn, void *const what, bust_renderer *const r, bust_fe_art const *const art)
{
	bust_hit_begin();
	bust_gfx_begin(r, 0);
	bust_fe_frame_end(r);   /* a frame of its own: the bar is drawn whatever was drawn before */
	fn(what, r, art);
	bust_fe_frame_end(r);
	bust_gfx_end(r);
}

/* Whether two pixels differ by `step` or more in a channel. A text's: INK_STEP, a letter, its outline or its shadow, not the
 * faint backdrop a glyph's cell leaves (16 a channel); a plate's: any change (its dark rim over a dark ground). */
enum { INK_STEP = 32 };
static bool differ(u32 const p, u32 const q, int const step)
{
	for (int k = 0; k < 24; k += 8) {
		int const d = (int)((p >> k) & 255u) - (int)((q >> k) & 255u);
		if (d >= step || d <= -step) {
			return true;
		}
	}
	return false;
}

/* The box of the pixels inside node n's box (2 round it) that differ between frames a and b. */
static void diff_box(u32 const *const a, u32 const *const b, int const w, int const h, bust_ui_node const *const n, s16 *const out)
{
	int const step = n->kind == BUST_UI_PLATE ? 1 : INK_STEP;
	int x0 = n->x0 - 2 < 0 ? 0 : n->x0 - 2, x1 = n->x1 + 2 > w ? w : n->x1 + 2;
	int y0 = n->y0 - 2 < 0 ? 0 : n->y0 - 2, y1 = n->y1 + 2 > h ? h : n->y1 + 2;
	int bx0 = x1, by0 = y1, bx1 = x0, by1 = y0;
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			if (differ(a[y * w + x], b[y * w + x], step)) {
				bx0 = x < bx0 ? x : bx0;
				bx1 = x + 1 > bx1 ? x + 1 : bx1;
				by0 = y < by0 ? y : by0;
				by1 = y + 1 > by1 ? y + 1 : by1;
			}
		}
	}
	out[0] = (s16)bx0; out[1] = (s16)by0; out[2] = (s16)bx1; out[3] = (s16)by1;
}

static int probe(probe_draw_fn const fn, void *const what, bust_renderer *const r, bust_fe_art const *const art, bust_ui_node *const nodes,
	int const max, s16 (*const ink)[4], int *const root)
{
	int n = 0;
	unsigned const hide = bust_ui_hide;
	bust_ui_hide = 0;
	bust_ui_record(nodes, max, &n);
	draw_once(fn, what, r, art);
	bust_ui_record(NULL, 0, NULL);
	int const recorded = n, top = bust_ui_link(nodes, &n, max);
	if (root) {
		*root = top;
	}
	int const w = bust_gfx_pixel_width(r), h = bust_gfx_pixel_height(r);
	if (ink && w > 0 && h > 0) {
		size_t const size = (size_t)w * (size_t)h;
		u32 *const frame = malloc(3 * size * sizeof *frame);
		if (frame) {
			memcpy(frame, bust_gfx_pixels(r), size * sizeof *frame);
			bust_ui_hide = 1u << BUST_UI_TEXT | 1u << BUST_UI_ICON;
			draw_once(fn, what, r, art);
			memcpy(frame + size, bust_gfx_pixels(r), size * sizeof *frame);
			bust_ui_hide |= 1u << BUST_UI_PLATE;
			draw_once(fn, what, r, art);
			memcpy(frame + 2 * size, bust_gfx_pixels(r), size * sizeof *frame);
			for (int i = 0; i < recorded; i++) {
				bust_ui_node const *const d = &nodes[i];
				if (d->kind == BUST_UI_TEXT || d->kind == BUST_UI_ICON) {
					diff_box(frame, frame + size, w, h, d, ink[i]);
				} else if (d->kind == BUST_UI_PLATE) {
					diff_box(frame + size, frame + 2 * size, w, h, d, ink[i]);
				} else {
					memset(ink[i], 0, sizeof ink[i]);
				}
			}
			free(frame);
			/* a group's: its members', the groups made last (the rows) before the ones they are in */
			for (int g = n - 1; g >= recorded; g--) {
				ink[g][0] = ink[g][1] = INT16_MAX;
				ink[g][2] = ink[g][3] = INT16_MIN;
				for (int c = nodes[g].child; c >= 0; c = nodes[c].next) {
					if (ink[c][2] > ink[c][0]) {
						ink[g][0] = ink[c][0] < ink[g][0] ? ink[c][0] : ink[g][0];
						ink[g][1] = ink[c][1] < ink[g][1] ? ink[c][1] : ink[g][1];
						ink[g][2] = ink[c][2] > ink[g][2] ? ink[c][2] : ink[g][2];
						ink[g][3] = ink[c][3] > ink[g][3] ? ink[c][3] : ink[g][3];
					}
				}
				if (ink[g][2] <= ink[g][0]) {
					memset(ink[g], 0, sizeof ink[g]);
				}
			}
		}
	}
	bust_ui_hide = hide;
	return n;
}

int bust_ui_probe_page(bust_option_page *const pg, bust_renderer *const r, bust_fe_art const *const art, bust_ui_node *const nodes, int const max, s16 (*const ink)[4],
	int *const root)
{
	return probe(draw_page, pg, r, art, nodes, max, ink, root);
}

int bust_ui_probe_shader_test(bust_shader_test *const t, bust_renderer *const r, bust_fe_art const *const art, bust_ui_node *const nodes, int const max,
	s16 (*const ink)[4], int *const root)
{
	return probe(draw_shader_test, t, r, art, nodes, max, ink, root);
}

int bust_ui_probe_netplay(bust_netplay *const np, bust_renderer *const r, bust_fe_art const *const art, bust_ui_node *const nodes, int const max,
	s16 (*const ink)[4], int *const root)
{
	return probe(draw_netplay, np, r, art, nodes, max, ink, root);
}

/* `shader_test:STAGE`: the BENCHMARK's screen at a stage (shader_test.h; loading, without, compiling, with, done, failed),
 * halfway through while it measures, 58 and 60 frames a second when done. */
static bool shader_test_of(char const *const stage, bust_shader_test *const t)
{
	static char const *const stages[] = { "loading", "without", "compiling", "with", "done", "failed" };
	bust_shader_test_open(t);
	for (int k = 0; k < BUST_ARRAY_LEN(stages); k++) {
		if (!strcmp(stage, stages[k])) {
			bust_shader_test_progress(t, k, 500);
			if (k == BUST_STEST_DONE) {
				bust_shader_test_result(t, 58, 60, true);
			} else if (k == BUST_STEST_FAILED) {
				bust_shader_test_fail(t);
			}
			return true;
		}
	}
	return false;
}

/* --bench N: the page drawn N times, a tick on each time and nothing shown; what one draw of it costs (the best of five
 * runs, the frame's begin and end left out), on stderr. */
static void bench_page(bust_option_page *const pg, bust_renderer *const r, bust_fe_art const *const art, int const n, char const *const page, char const *const tab)
{
	u64 best = UINT64_MAX;
	for (int run = 0; run < 5; run++) {
		u64 ns = 0;
		for (int i = 0; i < n; i++) {
			bust_hit_begin();
			bust_gfx_begin(r, 0);
			u64 const t0 = SDL_GetTicksNS();
			bust_option_page_draw_art(pg, r, art, (u32)i);
			ns += SDL_GetTicksNS() - t0;
		}
		best = ns < best ? ns : best;
	}
	fprintf(stderr, "bench: %s%s%s drawn in %.2f us\n", page, tab[0] ? ":" : "", tab, (double)best / 1000.0 / n);
}

/* ── --ui-dump ────────────────────────────────────────────────────────────── */

int bust_ui_dump_main(bust_assets *const a, int const argc, char **const argv, bust_ui_png_fn const png)
{
	char page[32] = "", tab[32] = "";
	char const *png_path = NULL;
	int w = 512, h = 256, cursor = -1, lang = 0, bench = 0, ask = -1;
	bool touch = false, phone = false, fixed = false;
	for (int i = 0; i < argc; i++) {
		if ((!strcmp(argv[i], "--disc") || !strcmp(argv[i], "--pack")) && i + 1 < argc) {
			i++;   /* main's */
		} else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
			sscanf(argv[++i], "%dx%d", &w, &h);
		} else if (!strcmp(argv[i], "--png") && i + 1 < argc) {
			png_path = argv[++i];
		} else if (!strcmp(argv[i], "--touch")) {
			touch = true;
		} else if (!strcmp(argv[i], "--phone")) {
			phone = touch = true;
		} else if (!strcmp(argv[i], "--fixed-set")) {
			fixed = true;
		} else if (!strcmp(argv[i], "--cursor") && i + 1 < argc) {
			cursor = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--ask") && i + 1 < argc) {
			ask = atoi(argv[++i]);   /* option_page.h bust_page_ask: the page with that question up */
		} else if (!strcmp(argv[i], "--bench") && i + 1 < argc) {
			bench = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--lang") && i + 1 < argc) {
			char const *const l = strchr("EFGIS", argv[++i][0]);
			lang = l && argv[i][0] ? (int)(l - "EFGIS") : 0;
		} else if (!page[0] && argv[i][0] != '-') {
			char const *const colon = strchr(argv[i], ':');
			snprintf(page, sizeof page, "%.*s", colon ? (int)(colon - argv[i]) : (int)strlen(argv[i]), argv[i]);
			if (colon) {
				snprintf(tab, sizeof tab, "%s", colon + 1);
			}
		}
	}
	if (!page[0] || w < 64 || h < 64 || w > 4096 || h > 4096) {
		fprintf(stderr, "--ui-dump PAGE[:TAB] [--size WxH] [--touch] [--phone] [--fixed-set] [--cursor N] [--ask N] [--lang E|F|G|I|S] [--png FILE] [--bench N]\n");
		return 2;
	}
	if (!a || !bust_content_ensure_default(a)) {
		fprintf(stderr, "ui-dump: no game data\n");
		return 1;
	}
	bust_lang_set(lang);
	bust_tr_reload(bust_content_engine_scripts());
	bust_settings *const s = bust_settings_create();
	if (phone) {
		bust_settings_set_device(s, BUST_OS_ANDROID, false);
	}
	bust_settings_set_fixed_set(s, fixed);
	bust_settings_set_has_touch(s, touch);
	bust_padicons_set_hand(false, NULL, touch);
	bust_icons_scheme const sc = bust_padicons_resolve_now(s);
	bust_padicons_set_scheme(&sc);
	bust_page_values_set_settings(s);
	static bust_mods m;
	static bust_records rec;
	bust_mods_default(&m);
	static bust_option_page pg;
	int rc = 1;
	bust_renderer *const r = bust_gfx_create(w, h);
	static bust_fe_art art;
	if (r) {
		bust_fe_art_load(&art, a, r, true);
	}
	static bust_shader_test st;
	enum { MAX = 1024 };
	bust_ui_node *const nodes = bust_calloc(MAX, sizeof *nodes);
	s16 (*const ink)[4] = bust_calloc(MAX, sizeof *ink);
	if (!nodes || !ink) {
		fprintf(stderr, "ui-dump: no memory\n");
	} else if (r && !strcmp(page, "shader_test")) {
		if (!shader_test_of(tab[0] ? tab : "loading", &st)) {
			fprintf(stderr, "ui-dump: shader_test:STAGE: loading, without, compiling, with, done or failed\n");
		} else {
			int root;
			int const n = bust_ui_probe_shader_test(&st, r, &art, nodes, MAX, ink, &root);
			bust_ui_write_json(stdout, nodes, n, root, w, h, ink);
			if (png_path && png) {
				draw_once(draw_shader_test, &st, r, &art);
				png(png_path, bust_gfx_pixels(r), bust_gfx_pixel_width(r), bust_gfx_pixel_height(r));
			}
			rc = 0;
		}
	} else if (r && bust_option_page_open(&pg, page, &m, &rec)) {
		for (int t = 0; tab[0] && t < pg.tab_count; t++) {
			if (!strcmp(pg.tabs[t], tab) || !strcmp(bust_tr(pg.tabs[t]), tab)) {
				bust_option_page_tab(&pg, t);
			}
		}
		if (cursor >= 0 && cursor < pg.count) {
			pg.cursor = cursor;
		}
		if (ask >= 0) {
			pg.asking = true;
			pg.ask_kind = ask;
			pg.sub = 0;
		}
		int root;
		int const n = bust_ui_probe_page(&pg, r, &art, nodes, MAX, ink, &root);
		bust_ui_write_json(stdout, nodes, n, root, w, h, ink);
		if (png_path && png) {
			bust_hit_begin();
			bust_gfx_begin(r, 0);
			bust_fe_frame_end(r);
			bust_option_page_draw_art(&pg, r, &art, 0);
			bust_fe_frame_end(r);
			bust_gfx_end(r);
			png(png_path, bust_gfx_pixels(r), bust_gfx_pixel_width(r), bust_gfx_pixel_height(r));
		}
		if (bench > 0) {
			bench_page(&pg, r, &art, bench, page, tab);
		}
		bust_option_page_abandon(&pg);
		rc = 0;
	} else {
		fprintf(stderr, "ui-dump: page \"%s\" does not open\n", page);
	}
	bust_free(nodes);
	bust_free(ink);
	if (r) {
		bust_fe_art_free(&art, r);
		bust_gfx_destroy(r);
	}
	bust_page_values_set_settings(NULL);
	bust_settings_destroy(s);
	return rc;
}
