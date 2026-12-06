/* disc_setup.c — the packs' directory, the import of a disc image into a pack, and the window that asks for the disc
 * (disc_setup.h). */
#include "disc_setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

#include "../format/discimg.h"
#include "../format/lang.h"
#include "../game/region.h"
#include "../gfx/gfx.h"
#include "../pack/deflate.h"
#include "../pack/pack.h"
#include "../pack/png.h"
#include "../platform/sdl.h"
#include "../script/content.h"
#include "../util/pool.h"
#include "disc_pack.h"
#include "font_text.h"
#include "hud.h"
#include "paths.h"
#include "settings.h"
#include "translate.h"
#include "ui_font.h"
#include "volume_bar.h"

/* ── the packs ──────────────────────────────────────────────────────────────── */

char const *bust_packs_dir(void)
{
	static char dir[1100];
	char const *const e = getenv("BUST_PACKS_DIR");
	if (e && *e) {
		snprintf(dir, sizeof dir, "%s%s", e, e[strlen(e) - 1] == '/' ? "" : "/");
	} else {
		snprintf(dir, sizeof dir, "%spacks/", bust_data_dir());
	}
	return dir;
}

void bust_pack_path_for(int region, char *const out, size_t n)
{
	snprintf(out, n, "%s%s.bustpak", bust_packs_dir(), bust_region_exe_name((bust_region)region));
}

bool bust_pack_info_read(char const *const path, bust_pack_info *const out)
{
	memset(out, 0, sizeof *out);
	snprintf(out->path, sizeof out->path, "%s", path);
	out->region = BUST_REGION_COUNT;
	out->content_version = -1;
	bust_pack *const p = bust_pack_open(path);
	if (!p) {
		return false;
	}
	for (int r = 0; r < BUST_REGION_COUNT; r++) {
		char name[64];
		snprintf(name, sizeof name, "file/%s", bust_region_exe_name((bust_region)r));
		if (bust_pack_find(p, name) >= 0) {
			out->region = r; break;
		}
	}
	out->content_version = bust_content_pack_version(p);
	out->current = out->content_version == bust_content_version();
	bust_pack_close(p);
	struct stat st;
	if (stat(path, &st) == 0) {
		out->size = (u64)st.st_size;
	}
	return true;
}

int bust_packs_scan(bust_pack_info *const out, int const max)
{
	int n = 0, count = 0;
	char **names = bust_disc_list_dir(bust_packs_dir(), ".bustpak", &n);
	for (int i = 0; i < n; i++) {
		if (count >= max) {
			break;
		}
		char path[1200];
		snprintf(path, sizeof path, "%s%s", bust_packs_dir(), names[i]);
		if (bust_pack_info_read(path, &out[count])) {
			count++;
		}
	}
	bust_disc_free_names(names, n);
	for (int i = 1; i < count; i++) {   /* by edition: PAL, NTSC-U, the Japanese, then the unknown */
		for (int j = i; j > 0 && out[j].region < out[j - 1].region; j--) {
			bust_pack_info t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
		}
	}
	return count;
}

int bust_disc_tree_region(char const *tree)
{
	for (int r = 0; r < BUST_REGION_COUNT; r++) {
		char path[1200];
		snprintf(path, sizeof path, "%s/%s", tree, bust_region_exe_name((bust_region)r));
		FILE *const f = fopen(path, "rb");
		if (f) {
			fclose(f); return r;
		}
	}
	return BUST_REGION_COUNT;
}

/* ── the import ─────────────────────────────────────────────────────────────── */

typedef struct { bust_import_ui const *ui; } pack_progress;

static void on_pack(void *user, bust_disc_step const step, int done, int const total)
{
	static char const *const text[BUST_DISC_STEP_COUNT] = { "Packing the graphics and sounds", "Packing the movies",
		"Packing the songs", "Finishing the pack" };
	pack_progress const *pp = user;
	if (pp->ui && pp->ui->progress) {
		pp->ui->progress(pp->ui->user, text[step], done, total);
	}
}

bust_import_result bust_disc_import(char const *image, bust_import_ui const *ui, char *out, size_t n, char *const err, size_t const en)
{
	if (err && en) {
		err[0] = 0;
	}
	if (!bust_make_dirs(bust_packs_dir())) {
		snprintf(err, en, "cannot make %s", bust_packs_dir()); return BUST_IMPORT_FAILED;
	}
	if (ui && ui->progress) {
		ui->progress(ui->user, "Reading the disc", 0, 0);
	}
	/* an image's edition from its root directory, so an edition already imported is asked about before the extraction */
	int region = BUST_REGION_COUNT;
	unsigned flags = 0;
	{
		char e[256];
		bust_discimg *const d = bust_discimg_open(image, e, sizeof e);
		for (int r = 0; r < BUST_REGION_COUNT; r++) {
			if (!d || region != BUST_REGION_COUNT) {
				break;
			}
			if (bust_discimg_has_root_file(d, bust_region_exe_name((bust_region)r))) {
				region = r;
			}
		}
		if (d) {
			bust_discimg_close(d);
		}
	}
	bust_pack_info existing;
	if (region < BUST_REGION_COUNT) {
		bust_pack_path_for(region, out, n);
		if (bust_pack_info_read(out, &existing) && ui && ui->replace && !ui->replace(ui->user, &existing)) {
			return BUST_IMPORT_KEPT;
		}
		if (ui && ui->options && !ui->options(ui->user, region, &flags)) {
			return BUST_IMPORT_CANCELLED;
		}
		if (ui && ui->progress) {
			ui->progress(ui->user, "Reading the disc", 0, 0);
		}
	}
	bool const asked = region < BUST_REGION_COUNT;
	char scratch[1200];
	snprintf(scratch, sizeof scratch, "%s.import", bust_packs_dir());
	bust_disc_tree *t = NULL;
	char const *tree = bust_disc_resolve(image, scratch, &t);
	if (!tree) {
		snprintf(err, en, "Cannot read the disc image"); return BUST_IMPORT_FAILED;
	}
	if (!asked) {
		region = bust_disc_tree_region(tree);   /* a tree, or an image whose root the reader could not list */
	}
	if (region >= BUST_REGION_COUNT) {
		bust_disc_tree_remove(t);
		snprintf(err, en, "Not a Bust a Groove disc");
		return BUST_IMPORT_FAILED;
	}
	bust_pack_path_for(region, out, n);
	if (!asked && bust_pack_info_read(out, &existing) && ui && ui->replace && !ui->replace(ui->user, &existing)) {
		bust_disc_tree_remove(t);
		return BUST_IMPORT_KEPT;
	}
	if (!asked && ui && ui->options && !ui->options(ui->user, region, &flags)) {
		bust_disc_tree_remove(t);
		return BUST_IMPORT_CANCELLED;
	}
	char part[1300];
	snprintf(part, sizeof part, "%s.part", out);
	pack_progress pp = { ui };
	int const rc = bust_disc_pack(tree, part, flags, on_pack, &pp);
	bust_disc_tree_remove(t);
	if (rc != 0) {
		remove(part);
		snprintf(err, en, "The pack could not be made (the log says why)");
		return BUST_IMPORT_FAILED;
	}
	if (!bust_replace_file(part, out)) {
		remove(part);
		snprintf(err, en, "cannot write %s", out);
		return BUST_IMPORT_FAILED;
	}
	bust_infof("pack: %s made from %s\n", out, image);
	return BUST_IMPORT_PACKED;
}

/* ── the window ─────────────────────────────────────────────────────────────── */

/* Drawn in one polygon pass: the panels as flat polygons behind (a larger depth), the text in the port's small font in
 * front (app/ui_font.h: mixed case, UTF-8 accents), every sentence through the language's table (bust_tr_sentence). */
enum {
	SW = 480,
	SH = 270,
};
#define C_BG 0x00180c28u
#define C_PANEL 0x00301848u
#define C_EDGE 0x00ff3d7fu
#define C_TEXT 0x00ffffffu
#define C_DIM 0x00a090b0u
#define C_HI 0x00ffd34du
#define C_SEL 0x00602880u
enum { D_BACK = 6, D_EDGE = 5, D_FILL = 4, D_MARK = 3, D_LIST = 2 };   /* the panels' depths: larger is further back */

typedef struct { int x, y, w, h; } box;

/* The languages offered: the disc's five, named in their own words (bust_lang's order). */
static char const *const lang_name[] = { "English", ("Fran\xc3\xa7" "ais"), "Deutsch", "Italiano", "Espa\xc3\xb1ol",
	"\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e" };   /* the last, Japanese: the port's text only (format/lang.h) */
enum { LANGS = BUST_LANG_CHOICES };

typedef struct {
	bust_platform plat;
	bust_renderer *r;
	bool change;
	bool first;            /* a first start: no settings yet, so the three steps are counted and the language is asked */
	bool automated;        /* the disc came from BUST_SETUP_DROP: no question without its answer in the environment */
	bool fonts;
	bust_pack_info packs[BUST_PACKS_MAX];
	int npacks;
	int sel;               /* 0 the language, 1 BROWSE, 2.. the packs */
	bool lang_open;        /* the language list is open */
	int lang_hover;
	bool lang_changed;
	char message[256];     /* an error to show over the main screen ("" none) */
	bool closed;
} setup;

static char const *tr(char const *const s) { return bust_tr_sentence(s); }

static bool inside(setup const *const s, box const b)
{
	bust_platform const *const p = &s->plat;
	return p->mouse_in && p->mouse_x >= b.x && p->mouse_x < b.x + b.w && p->mouse_y >= b.y && p->mouse_y < b.y + b.h;
}

static bool key(setup const *const s, int const k) { return bust_key_on(s->plat.keys_pressed, k); }

static void rect(setup *const s, box const b, u32 const rgb, int const depth)
{
	if (b.w > 0 && b.h > 0) {
		bust_gfx_tile(s->r, b.x, b.y, b.w, b.h, rgb & 0xffffff, (u16)depth, BUST_BLEND_OPAQUE);   /* untextured: the colour as it is */
	}
}

static void panel(setup *const s, box const b, u32 const fill, u32 const edge, int const depth)
{
	rect(s, b, edge, depth + 1);
	rect(s, (box){ b.x + 1, b.y + 1, b.w - 2, b.h - 2 }, fill, depth);
}

static void text(setup *const s, int x, int const y, char const *const t, u32 const c) { bust_ui_text(s->r, x, y, t, c); }
static void text_c(setup *const s, int const cx, int const y, char const *const t, u32 const c) { text(s, cx - bust_ui_text_width(t) / 2, y, t, c); }

static void frame_begin(setup *const s)
{
	bust_gfx_begin(s->r, C_BG);
	if (!s->fonts || !bust_font_text_draw_centred(s->r, BUST_TF_DISPLAY, "OpenGroove", SW / 2, 12, 28, C_HI, 0x00000000u)) {
		text_c(s, SW / 2, 22, "OpenGroove", C_HI);
	}
}

static void frame_end(setup *const s)
{
	bust_volume_bar_draw(s->r, 0, 0);
	bust_gfx_end(s->r);
	bust_platform_present(&s->plat, bust_gfx_pixels(s->r));
}

/* Under the title: what the window is for, and on a first start the step it is at (1 to 3; 0 none). */
static void subtitle(setup *const s, int const step)
{
	static char const *const steps[3] = { "Step 1 of 3: your disc", "Step 2 of 3: the language", "Step 3 of 3: the game's pack" };
	bool const counted = s->first && step >= 1 && step <= 3;
	text_c(s, SW / 2, counted ? 44 : 50, s->change ? tr("Change disc") : tr("Plays Bust a Groove from your own disc"), C_DIM);
	if (counted) {
		text_c(s, SW / 2, 56, tr(steps[step - 1]), C_HI);
	}
}

static void button(setup *const s, box const b, char const *const label, bool sel)
{
	panel(s, b, sel ? C_SEL : C_PANEL, sel ? C_HI : C_EDGE, D_FILL);
	text_c(s, b.x + b.w / 2, b.y + (b.h - 7) / 2, label, sel ? C_HI : C_TEXT);
}

static char const *region_label(int r)
{
	return r == BUST_REGION_PAL ? tr("PAL (Europe)") : r == BUST_REGION_NTSC_U ? tr("NTSC-U (North America)")
		: r == BUST_REGION_JA ? tr("Japan") : tr("Unknown edition");
}

static box const LANG = { SW - 104, 6, 98, 14 };
static box lang_row(int i) { return (box){ LANG.x, LANG.y + LANG.h + 12 * i, LANG.w, 12 }; }
static box const BROWSE = { SW / 2 - 50, 110, 100, 20 };
static box pack_row(int i) { return (box){ 40, 168 + 16 * i, SW - 80, 14 }; }

/* The language chosen: the sentences reloaded for it at once (the words too; bust_lang is the game's language). */
static void set_language(setup *const s, int const l)
{
	if (l < 0 || l >= LANGS || l == bust_lang_text()) {
		return;
	}
	bust_lang_choose(l);
	bust_tr_reload(bust_content_engine_scripts());
	s->lang_changed = true;
}

static void draw_language(setup *const s)
{
	char label[64];
	snprintf(label, sizeof label, "%s  v", lang_name[bust_lang_text() >= 0 && bust_lang_text() < LANGS ? bust_lang_text() : 0]);
	panel(s, LANG, s->sel == 0 ? C_SEL : C_PANEL, s->sel == 0 ? C_HI : C_EDGE, D_FILL);
	text(s, LANG.x + 5, LANG.y + 4, label, s->sel == 0 ? C_HI : C_TEXT);
	if (!s->lang_open) {
		return;
	}
	for (int i = 0; i < LANGS; i++) {   /* the list, over everything under it */
		box const b = lang_row(i);
		rect(s, b, i == s->lang_hover ? C_SEL : C_PANEL, D_LIST);
		text(s, b.x + 5, b.y + 3, lang_name[i], i == bust_lang_text() ? C_HI : C_TEXT);
	}
	rect(s, (box){ LANG.x - 1, LANG.y + LANG.h, LANG.w + 2, 12 * LANGS + 1 }, C_EDGE, D_LIST + 1);
}

static void draw_main(setup *const s)
{
	frame_begin(s);
	subtitle(s, 1);
	panel(s, (box){ 40, 66, SW - 80, 74 }, C_PANEL, C_EDGE, D_BACK - 1);
	text_c(s, SW / 2, 76, tr("Drop your disc's .cue or .bin on this window"), C_TEXT);
	text_c(s, SW / 2, 90, tr("(a .cue / .bin dump keeps the music and movies)"), C_DIM);
	button(s, BROWSE, tr("Browse..."), s->sel == 1);
	if (s->npacks) {
		text(s, 40, 152, tr("Or play a disc you already imported:"), C_TEXT);
		for (int i = 0; i < s->npacks; i++) {
			bust_pack_info const *const p = &s->packs[i];
			box const b = pack_row(i);
			bool const sel = s->sel == i + 2;
			if (sel) {
				rect(s, b, C_SEL, D_MARK);
			}
			char size[32];
			snprintf(size, sizeof size, "%u MB", (unsigned)(p->size >> 20));
			u32 const c = sel ? C_HI : p->current ? C_TEXT : C_DIM;
			text(s, b.x + 4, b.y + 4, region_label(p->region), c);
			text(s, b.x + 220 - bust_ui_text_width(size), b.y + 4, size, c);
			text(s, b.x + 236, b.y + 4, p->current ? tr("up to date") : tr("made by another version"), c);
		}
	}
	if (s->message[0]) {
		panel(s, (box){ 20, SH - 44, SW - 40, 18 }, 0x00400010u, C_EDGE, D_MARK);
		text_c(s, SW / 2, SH - 38, tr(s->message), C_TEXT);
	}
	text_c(s, SW / 2, SH - 16, s->change ? tr("Esc: back to the game") : tr("Esc: quit"), C_DIM);
	draw_language(s);
	frame_end(s);
}

/* BUST_SETUP_SHOT=FILE.png: the frame drawn written there (automation), the window then closed */
static bool shot(setup *const s)
{
	char const *const path = getenv("BUST_SETUP_SHOT");
	if (!path || !*path) {
		return false;
	}
	u32 const *const px = bust_gfx_pixels(s->r);
	u8 *rgba = bust_alloc((size_t)SW * SH * 4);
	for (int i = 0; rgba && i < SW * SH; i++) {
		rgba[i * 4] = (u8)(px[i] >> 16); rgba[i * 4 + 1] = (u8)(px[i] >> 8); rgba[i * 4 + 2] = (u8)px[i]; rgba[i * 4 + 3] = 0xff;
	}
	size_t len = 0;
	u8 *png = rgba ? bust_png_encode(rgba, SW, SH, 4, &len) : NULL;
	if (png) {
		bust_write_file(path, png, len, false);
	}
	bust_free(png);
	bust_free(rgba);
	return true;
}

static void pump(setup *const s)
{
	bust_platform_poll_input(&s->plat);
	if (bust_platform_quit(&s->plat)) {
		s->closed = true;
	}
}

/* the import's progress: the step, a bar when its length is known */
static void on_progress(void *const user, char const *const step, int done, int const total)
{
	setup *const s = user;
	pump(s);
	frame_begin(s);
	subtitle(s, 0);
	text_c(s, SW / 2, 110, tr(step), C_TEXT);
	box const bar = { 60, 128, SW - 120, 14 };
	panel(s, bar, C_PANEL, C_EDGE, D_FILL);
	if (total > 0) {
		rect(s, (box){ bar.x + 2, bar.y + 2, (bar.w - 4) * (done > total ? total : done) / total, bar.h - 4 }, C_HI, D_MARK);
	}
	text_c(s, SW / 2, 156, total > 0 ? tr("Once for every disc") : tr("A few seconds"), C_DIM);
	frame_end(s);
}

/* MAKE IT AGAIN / KEEP IT for an edition already imported */
static bool on_replace(void *const user, bust_pack_info const *const existing)
{
	setup *const s = user;
	char const *const auto_answer = getenv("BUST_SETUP_REPLACE");   /* automation: yes / no */
	if (auto_answer && *auto_answer) {
		return auto_answer[0] == 'y';
	}
	int choice = existing->current ? 1 : 0;   /* the default: keep an up-to-date pack, replace an older one */
	box const b[2] = { { SW / 2 - 130, 150, 120, 20 }, { SW / 2 + 10, 150, 120, 20 } };
	for (;;) {
		pump(s);
		if (s->closed) {
			return false;
		}
		for (int i = 0; i < 2; i++) {
			if (s->plat.mouse_moved && inside(s, b[i])) {
				choice = i;
			}
		}
		if (key(s, BUST_KEY_LEFT) || key(s, BUST_KEY_RIGHT) || key(s, BUST_KEY_TAB)) {
			choice ^= 1;
		}
		if (key(s, BUST_KEY_ENTER) || key(s, BUST_KEY_SPACE)) {
			return choice == 0;
		}
		if (key(s, BUST_KEY_ESCAPE)) {
			return false;
		}
		if (s->plat.mouse_released & BUST_MOUSE_LEFT) {
			for (int i = 0; i < 2; i++) {
				if (inside(s, b[i])) {
					return i == 0;
				}
			}
		}
		frame_begin(s);
		subtitle(s, 0);
		text_c(s, SW / 2, 90, tr("Already imported:"), C_TEXT);
		text_c(s, SW / 2, 102, region_label(existing->region), C_HI);
		text_c(s, SW / 2, 118, existing->current ? tr("Its pack is up to date. Make it again anyway?")
			: tr("Its pack was made by another version. Make it again?"), C_DIM);
		button(s, b[0], tr("Make it again"), choice == 0);
		button(s, b[1], tr("Keep it"), choice == 1);
		frame_end(s);
		bust_platform_delay(15);
	}
}

/* A step's CONFIRM: a choice is only selected by a click or the keys, and the step goes on from this button or Enter
 * (the pointer crossing another choice on its way here changes nothing). */
static box confirm_box(int const y) { return (box){ SW / 2 - 60, y, 120, 20 }; }

static bool confirm_clicked(setup const *const s, box const b) { return (s->plat.mouse_released & BUST_MOUSE_LEFT) && inside(s, b); }

static void draw_confirm(setup *s, box const b) { button(s, b, tr("Confirm"), inside(s, b)); }

/* Step 2 of a first start: the game's language, the system's (or the one picked on the first screen) offered. False:
 * Esc, back to the disc. */
static box choice_row(int i) { return (box){ SW / 2 - 80, 92 + 17 * i, 160, 15 }; }

static bool ask_language(setup *s, bool const once)
{
	int sel = bust_lang_text() >= 0 && bust_lang_text() < LANGS ? bust_lang_text() : 0;
	box const ok = confirm_box(222);
	for (;;) {
		pump(s);
		if (s->closed) {
			return false;
		}
		if (key(s, BUST_KEY_DOWN) || key(s, BUST_KEY_TAB)) {
			sel = (sel + 1) % LANGS;
		}
		if (key(s, BUST_KEY_UP)) {
			sel = (sel + LANGS - 1) % LANGS;
		}
		if (s->plat.mouse_released & BUST_MOUSE_LEFT) {
			for (int i = 0; i < LANGS; i++) {
				if (inside(s, choice_row(i))) {
					sel = i;
				}
			}
		}
		if (key(s, BUST_KEY_ENTER) || key(s, BUST_KEY_SPACE) || confirm_clicked(s, ok)) {
			set_language(s, sel); s->lang_changed = true; return true;
		}
		if (key(s, BUST_KEY_ESCAPE)) {
			return false;
		}
		frame_begin(s);
		subtitle(s, 2);
		text_c(s, SW / 2, 74, tr("Choose the game's language"), C_TEXT);
		for (int i = 0; i < LANGS; i++) {
			box const b = choice_row(i);
			panel(s, b, i == sel ? C_SEL : C_PANEL, i == sel ? C_HI : C_EDGE, D_FILL);
			text_c(s, b.x + b.w / 2, b.y + 4, lang_name[i], i == sel ? C_HI : C_TEXT);
		}
		text_c(s, SW / 2, 202, tr("You can change it later in the options"), C_DIM);
		draw_confirm(s, ok);
		text_c(s, SW / 2, SH - 16, tr("Up / Down: choose    Enter: confirm    Esc: back"), C_DIM);
		frame_end(s);
		if (once) {
			return true;
		}
		bust_platform_delay(15);
	}
}

/* ── the pack's size and setup time, shown before the choice ─────────────────── */

/* Each edition's pack, smaller and quicker, in bytes, as this version makes it (tests/test_disc_setup.c checks them
 * against a pack made from the disc it is given). */
static u64 const pack_bytes[BUST_REGION_COUNT][2] = {
	{ 204728671u, 257453799u },   /* PAL */
	{ 205690797u, 258418501u },   /* NTSC-U */
	{ 165368968u, 211764080u },   /* Japanese */
};

u64 bust_disc_pack_bytes(int const region, bool const quick)
{
	return region >= 0 && region < BUST_REGION_COUNT ? pack_bytes[region][quick ? 1 : 0] : 0;
}

/* A PAL pack's time on the reference machine, in seconds: a part that one processor does and a part shared out over
 * the processors (fitted to runs on 1, 2, 4 and 8 of its cores: within 0.4 s of each), smaller and quicker. The other
 * editions' packs are as long within a few percent. */
static double const pack_fixed_s[2] = { 3.4, 1.6 }, pack_shared_s[2] = { 36.3, 15.5 };
/* The image's extraction before it (read once from the disc image; a cold read from an SSD). */
#define EXTRACT_S 1.0
/* calibrate()'s time on the reference machine, in microseconds */
#define CALIBRATE_REF_US 40000.0

/* The machine's speed against the reference machine: one processor's time for a fixed deflate (the archives' and
 * the movies' work), the best of three. */
static double calibrate(void)
{
	enum { N = 1 << 20 };
	u8 *buf = bust_alloc(N);
	if (!buf) {
		return 1.0;
	}
	u32 x = 0x12345678u;
	for (int i = 0; i < N; i++) {   /* runs and repeats a deflate finds, as in the game's data */
		x = x * 1664525u + 1013904223u;
		buf[i] = (x >> 28) < 6 && i >= 64 ? buf[i - 1 - (int)((x >> 8) & 63)] : (u8)(x >> 24);
	}
	u64 best = 0;
	for (int r = 0; r < 3; r++) {
		u64 const t0 = bust_platform_ticks_us();
		size_t n = 0;
		u8 *out = bust_deflate(buf, N, &n);
		u64 const t = bust_platform_ticks_us() - t0;
		bust_free(out);
		if (!best || t < best) {
			best = t;
		}
	}
	bust_free(buf);
	if (getenv("BUST_SETUP_CALIBRATE")) {
		bust_infof("setup: calibrate %llu us\n", (unsigned long long)best);
	}
	return CALIBRATE_REF_US > 0.0 && best ? (double)best / CALIBRATE_REF_US : 1.0;
}

/* The setup's seconds for a pack (0 smaller, 1 quicker) on this machine. Inferred: the logical processors past four
 * count half (two threads of a core share it; the reference machine's 16 gave what 10 cores would). */
static double setup_seconds(int const quick, double const speed)
{
	int const p = bust_pool_processors();
	double const cores = p <= 4 ? (p > 0 ? p : 1) : 4.0 + (p - 4) * 0.5;
	return EXTRACT_S + speed * (pack_fixed_s[quick] + pack_shared_s[quick] / cores);
}

/* "about 10 s", "about 2 min" */
static void format_seconds(double const t, char *const out, size_t const n)
{
	if (t < 57.5) {
		int s = (int)(t / 5.0 + 0.5) * 5;
		snprintf(out, n, "%s %d s", tr("about"), s < 5 ? 5 : s);
	} else {
		snprintf(out, n, "%s %d min", tr("about"), (int)(t / 60.0 + 0.5));
	}
}

/* The last step: the pack made smaller, or sooner, for the edition `region`. 0 smaller, 1 sooner, -1 Esc. The one
 * offered first: smaller on a machine of four processors or more, where the coders' work is spread out. A choice is
 * selected by a click or the keys, and made with CONFIRM or Enter. */
static int ask_pack(setup *s, int const region, bool const once)
{
	int choice = bust_pool_processors() >= 4 ? 0 : 1;
	box const b[2] = { { 30, 84, 205, 74 }, { SW - 235, 84, 205, 74 } };
	box const ok = confirm_box(206);
	static char const *const title[2] = { "Smaller pack", "Quicker setup" };
	int const ed = region >= 0 && region < BUST_REGION_COUNT ? region : BUST_REGION_PAL;
	double const speed = calibrate();
	char size[2][32], time[2][32];
	for (int i = 0; i < 2; i++) {
		snprintf(size[i], sizeof size[i], "%u %s", (unsigned)(pack_bytes[ed][i] >> 20), tr("MB"));
		format_seconds(setup_seconds(i, speed), time[i], sizeof time[i]);
	}
	for (;;) {
		pump(s);
		if (s->closed) {
			return -1;
		}
		if (key(s, BUST_KEY_LEFT) || key(s, BUST_KEY_RIGHT) || key(s, BUST_KEY_TAB)) {
			choice ^= 1;
		}
		if (s->plat.mouse_released & BUST_MOUSE_LEFT) {
			for (int i = 0; i < 2; i++) {
				if (inside(s, b[i])) {
					choice = i;
				}
			}
		}
		if (key(s, BUST_KEY_ENTER) || key(s, BUST_KEY_SPACE) || confirm_clicked(s, ok)) {
			return choice;
		}
		if (key(s, BUST_KEY_ESCAPE)) {
			return -1;
		}
		frame_begin(s);
		subtitle(s, 3);
		text_c(s, SW / 2, 70, tr("How should the game's pack be made?"), C_TEXT);
		for (int i = 0; i < 2; i++) {
			bool const sel = choice == i;
			u32 const label = sel ? C_TEXT : C_DIM, value = sel ? C_HI : C_TEXT;
			int const l = b[i].x + 14, r = b[i].x + b[i].w - 14;
			panel(s, b[i], sel ? C_SEL : C_PANEL, sel ? C_HI : C_EDGE, D_FILL);
			text_c(s, b[i].x + b[i].w / 2, b[i].y + 12, tr(title[i]), sel ? C_HI : C_TEXT);
			text(s, l, b[i].y + 34, tr("Pack size"), label);
			text(s, r - bust_ui_text_width(size[i]), b[i].y + 34, size[i], value);
			text(s, l, b[i].y + 50, tr("Setup time"), label);
			text(s, r - bust_ui_text_width(time[i]), b[i].y + 50, time[i], value);
		}
		text_c(s, SW / 2, 170, tr("The game plays the same either way."), C_TEXT);
		text_c(s, SW / 2, 184, tr("Only the setup's time and the disk space differ."), C_DIM);
		draw_confirm(s, ok);
		text_c(s, SW / 2, SH - 16, tr("Left / Right: choose    Enter: confirm    Esc: back"), C_DIM);
		frame_end(s);
		if (once) {
			return choice;
		}
		bust_platform_delay(15);
	}
}

/* The questions before a pack is made: on a first start the language, then how the pack is made. */
static bool on_options(void *const user, int const region, unsigned *const flags)
{
	setup *s = user;
	char const *const quick = getenv("BUST_SETUP_QUICK");   /* automation: yes / no */
	if (quick && *quick) {
		if (quick[0] == 'y') {
			*flags |= BUST_DISC_PACK_QUICK;
		}
		return true;
	}
	if (s->automated) {
		return true;
	}
	if (s->first && !ask_language(s, false)) {
		return false;
	}
	int const c = ask_pack(s, region, false);
	if (c < 0) {
		return false;
	}
	if (c == 1) {
		*flags |= BUST_DISC_PACK_QUICK;
	}
	return true;
}

static bool import(setup *s, char const *image, char *const out, size_t const n, bool *const packed)
{
	bust_import_ui const ui = { on_replace, on_progress, on_options, s };
	char err[256];
	bust_import_result const r = bust_disc_import(image, &ui, out, n, err, sizeof err);
	if (r == BUST_IMPORT_CANCELLED) {
		return false;
	}
	if (r == BUST_IMPORT_FAILED) {
		snprintf(s->message, sizeof s->message, "%s", err);
		return false;
	}
	*packed = r == BUST_IMPORT_PACKED;
	return true;
}

static bool browse(char *out, size_t n)
{
	return bust_platform_pick_file("Your Bust a Groove disc image (.cue, .bin, .iso) or a pack", "Disc image or pack", "cue;bin;iso;bustpak", out, n);
}

/* The language list open: Up / Down / Enter / Esc and the pointer; true while it takes the input. */
static bool language_input(setup *s)
{
	if (!s->lang_open) {
		return false;
	}
	if (s->plat.mouse_moved) {
		for (int i = 0; i < LANGS; i++) {
			if (inside(s, lang_row(i))) {
				s->lang_hover = i;
			}
		}
	}
	if (key(s, BUST_KEY_DOWN)) {
		s->lang_hover = (s->lang_hover + 1) % LANGS;
	}
	if (key(s, BUST_KEY_UP)) {
		s->lang_hover = (s->lang_hover + LANGS - 1) % LANGS;
	}
	if (key(s, BUST_KEY_ENTER) || key(s, BUST_KEY_SPACE)) {
		set_language(s, s->lang_hover); s->lang_open = false;
	}
	if (key(s, BUST_KEY_ESCAPE)) {
		s->lang_open = false;
	}
	if (s->plat.mouse_released & BUST_MOUSE_LEFT) {
		for (int i = 0; i < LANGS; i++) {
			if (inside(s, lang_row(i))) {
				set_language(s, i);
			}
		}
		s->lang_open = false;   /* a click anywhere closes it */
	}
	return true;
}

bust_setup_result bust_disc_setup_run(char const *const exe_dir, char const *const settings_path, bool const change, char *out, size_t n)
{
	static setup s;
	memset(&s, 0, sizeof s);
	s.change = change;
	s.sel = 1;
	{
		char fd[1100];
		snprintf(fd, sizeof fd, "%sfonts", exe_dir ? exe_dir : "");
		bust_font_text_set_dir(fd);
		s.fonts = bust_font_text_available(BUST_TF_DISPLAY);
	}
	/* the language: the settings file's (CHANGE DISC), else English */
	bust_settings *const set = bust_settings_create();
	bool const had_settings = set && settings_path && bust_settings_load(set, settings_path);
	int lang = had_settings ? bust_settings_language(set) : 0;
	s.first = !had_settings && !change;
	char sys[3];
	if (s.first && bust_platform_system_language(sys)) {   /* a first start: the system's language, where the game has it */
		static char const *const code[LANGS] = { "en", "fr", "de", "it", "es", "ja" };
		for (int i = 0; i < LANGS; i++) {
			if (!strcmp(sys, code[i])) {
				lang = i;
			}
		}
	}
	bust_lang_choose(lang);
	s.lang_changed = s.first && lang != 0;   /* the system's language is the game's unless another is picked */
	bust_tr_reload(bust_content_engine_scripts());
	if (!bust_platform_open(&s.plat, change ? "OpenGroove: change disc" : "OpenGroove", SW, SH)) {
		bust_settings_destroy(set); return BUST_SETUP_CLOSED;
	}
	s.r = bust_gfx_create(SW, SH);
	s.npacks = bust_packs_scan(s.packs, BUST_PACKS_MAX);
	char const *auto_drop = getenv("BUST_SETUP_DROP");   /* automation: a file dropped on the first frame */
	{   /* automation: BUST_SETUP_LANG=N picks a language on the first frame */
		char const *const al = getenv("BUST_SETUP_LANG");
		if (al && *al) {
			set_language(&s, atoi(al));
		}
	}
	bool done = false, imported = false;
	while (!done && !s.closed) {
		pump(&s);
		if (s.closed) {
			break;
		}
		char image[1024] = "";
		if (auto_drop && *auto_drop) {
			snprintf(image, sizeof image, "%s", auto_drop); auto_drop = NULL; s.automated = true;
		} else {
			s.automated = false;
		}
		if (s.plat.dropped[0]) {
			snprintf(image, sizeof image, "%s", s.plat.dropped); s.plat.dropped[0] = 0;
		}
		int act = -1;
		if (!language_input(&s)) {
			int const items = 2 + s.npacks;
			if (s.plat.mouse_moved) {
				if (inside(&s, LANG)) {
					s.sel = 0;
				}
				if (inside(&s, BROWSE)) {
					s.sel = 1;
				}
				for (int i = 0; i < s.npacks; i++) {
					if (inside(&s, pack_row(i))) {
						s.sel = i + 2;
					}
				}
			}
			if (key(&s, BUST_KEY_DOWN) || key(&s, BUST_KEY_TAB)) {
				s.sel = (s.sel + 1) % items;
			}
			if (key(&s, BUST_KEY_UP)) {
				s.sel = (s.sel + items - 1) % items;
			}
			if (key(&s, BUST_KEY_ENTER) || key(&s, BUST_KEY_SPACE)) {
				act = s.sel;
			}
			if (s.plat.mouse_released & BUST_MOUSE_LEFT) {
				if (inside(&s, LANG)) {
					act = 0;
				}
				if (inside(&s, BROWSE)) {
					act = 1;
				}
				for (int i = 0; i < s.npacks; i++) {
					if (inside(&s, pack_row(i))) {
						act = i + 2;
					}
				}
			}
			if (key(&s, BUST_KEY_ESCAPE)) {
				s.closed = true; break;
			}
		}
		if (act == 0) {
			s.lang_open = true; s.lang_hover = bust_lang_text();
		}
		if (act == 1 && !browse(image, sizeof image)) {
			image[0] = 0;
		}
		bust_platform_host_path(image, sizeof image);   /* a Flatpak's portal copy names the .cue alone: its .bin is beside the host's */
		if (act >= 2) {
			snprintf(out, n, "%s", s.packs[act - 2].path); done = true; break;
		}
		size_t const il = strlen(image);
		if (il > 8 && !strcmp(image + il - 8, ".bustpak")) {   /* a pack made elsewhere (bustpack): played as it is */
			bust_pack_info pi;
			if (bust_pack_info_read(image, &pi)) {
				snprintf(out, n, "%s", image); done = true; break;
			}
			snprintf(s.message, sizeof s.message, "That file is no pack");
			image[0] = 0;
		}
		if (image[0]) {
			s.message[0] = 0;
			if (import(&s, image, out, n, &imported)) {
				done = true;
			}
			s.npacks = bust_packs_scan(s.packs, BUST_PACKS_MAX);
			continue;
		}
		{   /* automation: BUST_SETUP_SCREEN=language|pack draws that step once, for BUST_SETUP_SHOT */
			char const *const screen = getenv("BUST_SETUP_SCREEN");
			if (screen && !strcmp(screen, "language")) {
				ask_language(&s, true);
			} else if (screen && !strcmp(screen, "pack")) {
				ask_pack(&s, BUST_REGION_PAL, true);
			} else {
				draw_main(&s);
			}
		}
		if (shot(&s)) {
			break;
		}
		bust_platform_delay(15);
	}
	/* a language chosen here is the game's from now on (the settings file, as SYSTEM's LANGUAGE writes it) */
	if (s.lang_changed && set && settings_path) {
		bust_settings_set_language(set, bust_lang_text());
		bust_settings_save(set, settings_path);
	}
	bust_settings_destroy(set);
	bust_font_text_release(s.r);
	bust_gfx_destroy(s.r);
	bust_platform_close(&s.plat);
	return !done ? BUST_SETUP_CLOSED : imported ? BUST_SETUP_IMPORTED : BUST_SETUP_PICKED;
}
