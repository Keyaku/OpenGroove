/* page.c — see page.h. */
#include "page.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/assets.h"
#include "../game/frontend.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "content.h"
#include "menu.h"
#include "mod_settings.h"

/* `s`, an id of the text table or the text itself. */
static char const *page_text(char const *const s) { return strncmp(s, "settings.", 9) ? s : bust_text(s); }

/* Text `i` of `key`, or the one its id names; empty when there is none. */
static void text_of(bdat const *const f, int const sec, char const *const key, int const i, char *const out, size_t const n)
{
	char word[BUST_PAGE_TEXT];
	out[0] = 0;
	if (bdat_text_at(f, sec, key, i, word, sizeof word)) {
		snprintf(out, n, "%s", page_text(word));
	}
}

/* A [rows] section: its heading, then a row a name. `settings.mobile_os` stays an id: the page knows the system. */
static int listed_rows(bdat const *const f, int const sec, char const *const page, bust_page_row *const rows, int n)
{
	char word[BUST_PAGE_TEXT];
	for (int i = bdat_text(f, sec, "heading", word, sizeof word) ? -1 : 0; i < 0 || bdat_text_at(f, sec, "rows", i, word, sizeof word); i++) {
		if (n >= BUST_PAGE_ROWS) {
			bust_warnf("page: %s: more than %d rows\n", page, BUST_PAGE_ROWS);
			break;
		}
		bust_page_row *const r = &rows[n++];
		memset(r, 0, sizeof *r);
		r->setting = -1;
		r->listed = true;
		r->enabled = i >= 0;
		r->kind = i < 0 ? BUST_PAGE_HEADER : BUST_PAGE_OPTION;
		if (i < 0) {
			snprintf(r->label, sizeof r->label, "%s", strcmp(word, "settings.mobile_os") ? page_text(word) : word);
		} else {
			snprintf(r->option, sizeof r->option, "%s", word);
		}
	}
	return n;
}

/* A [row]'s or a [legend]'s own keys. */
static void row_keys(bdat const *const f, int const sec, bust_page_row *const r)
{
	s64 range[3], art[4], rgb[3];
	bdat_text(f, sec, "option", r->option, sizeof r->option);
	bdat_text(f, sec, "action", r->action, sizeof r->action);
	bdat_text(f, sec, "script", r->script, sizeof r->script);
	r->kind = r->option[0] ? BUST_PAGE_OPTION : BUST_PAGE_ACTION;
	int const c = bdat_count(f, sec, "choices");
	for (int k = 0; k < c && r->choice_count < BUST_PAGE_CHOICES; k++) {
		bdat_text_at(f, sec, "choices", k, r->choices[r->choice_count++], sizeof r->choices[0]);
	}
	if (bdat_ints(f, sec, "range", range, 3) == 3 && range[2] > 0 && range[1] > range[0]) {
		r->slider = true;
		r->lo = (int)range[0]; r->hi = (int)range[1]; r->step = (int)range[2];
	}
	bdat_text(f, sec, "unit", r->unit, sizeof r->unit);
	r->pick = r->option[0] && r->action[0];
	bdat_text(f, sec, "badge", r->badge, sizeof r->badge);
	bdat_text(f, sec, "text", r->text, sizeof r->text);
	if (bdat_ints(f, sec, "badge_art", art, 4) == 4) {
		for (int k = 0; k < 4; k++) {
			r->badge_art[k] = (s16)art[k];
		}
	}
	if (bdat_ints(f, sec, "colour", rgb, 3) == 3) {
		r->colour = ((u32)rgb[0] & 0xffu) << 16 | ((u32)rgb[1] & 0xffu) << 8 | ((u32)rgb[2] & 0xffu);
	}
	for (int k = 0; k < 3; k++) {
		text_of(f, sec, "confirm", k, r->confirm[k], sizeof r->confirm[k]);
	}
}

/* A mod's own setting (script/mod_settings.h): what the row does not say of its values is the declaration's. */
static void take_declared(bust_page_row *const r)
{
	bust_mod_setting const *const d = bust_modsetting(r->option);
	if (!d) {
		return;
	}
	if (!r->label[0]) {
		snprintf(r->label, sizeof r->label, "%s", d->label);
	}
	if (!r->choice_count && !r->slider) {
		r->slider = d->choice_count == 0;
		r->lo = d->lo; r->hi = d->hi; r->step = d->step;
		r->choice_count = d->choice_count;
		memcpy(r->choices, d->choices, sizeof r->choices);
	}
}

/* Section `sec` as one row at `r`; false when it makes none (*ok false when it is wrong). */
static bool section_row(bdat const *const f, int const sec, char const *const kind, bust_page_ctx const *const ctx, bust_page_row *const r, bool *const ok)
{
	bool const header = !strcmp(kind, "header"), legend = !strcmp(kind, "legend");
	memset(r, 0, sizeof *r);
	r->setting = -1;
	r->colour = 0xffff00u;   /* the original's music volume */
	text_of(f, sec, "label", 0, r->label, sizeof r->label);
	if (!strcmp(kind, "tab")) {
		r->kind = BUST_PAGE_TAB;
		return true;
	}
	char word[8];
	s64 one[1];
	r->keep = bdat_text(f, sec, "reset", word, sizeof word) && !strcmp(word, "false");
	r->resets = !r->keep && bdat_ints(f, sec, "reset", one, 1) == 1;
	r->reset = r->resets ? (s32)one[0] : 0;
	r->gap = bdat_ints(f, sec, "gap", one, 1) == 1 ? (int)one[0] : 0;
	if (header) {
		r->kind = BUST_PAGE_HEADER;
	} else if (legend) {
		r->kind = BUST_PAGE_LEGEND;
		bdat_text(f, sec, "play", r->play, sizeof r->play);
		bdat_text(f, sec, "stop", r->stop, sizeof r->stop);
	} else {
		row_keys(f, sec, r);
		take_declared(r);
	}
	if ((!r->label[0] && !legend) || (r->kind == BUST_PAGE_OPTION && !r->choice_count && !r->slider && !r->pick) || (r->kind == BUST_PAGE_ACTION && !r->action[0])) {
		char err[300] = "";
		bdat_fail(f, bdat_item_line(f, sec, 0), err, sizeof err, "a label, and choices, a range = LO HI STEP or an action (a setting), or an action");
		bust_errorf("page: %s\n", err);
		*ok = false;
		return false;
	}
	if (!bust_menu_condition(f, sec, "visible", NULL, ctx && ctx->all_unlocked, ok)) {
		return false;
	}
	r->enabled = !header && !legend && bust_menu_condition(f, sec, "available", NULL, ctx && ctx->all_unlocked, ok);
	return true;
}

/* The rows of one of the page's files after the `n` there are; their count then, -1 when the file is wrong. */
static int file_rows(bdat const *const f, char const *const name, bust_page_ctx const *const ctx, bust_page_row *const rows, int n)
{
	bool ok = true;
	for (int sec = 0; sec < bdat_sections(f) && ok; sec++) {
		char kind[16];
		bdat_section_name(f, sec, kind, sizeof kind);
		if (!strcmp(kind, "rows")) {
			if (bust_menu_condition(f, sec, "visible", NULL, ctx && ctx->all_unlocked, &ok)) {
				n = listed_rows(f, sec, name, rows, n);
			}
		} else if (!strcmp(kind, "row") || !strcmp(kind, "header") || !strcmp(kind, "legend") || !strcmp(kind, "tab")) {
			if (n >= BUST_PAGE_ROWS) {
				bust_warnf("page: %s: more than %d rows\n", name, BUST_PAGE_ROWS);
				break;
			}
			n += section_row(f, sec, kind, ctx, &rows[n], &ok);
		}
	}
	return ok ? n : -1;
}

int bust_script_page_rows(char const *const name, bust_page_ctx const *ctx, bust_page_row *const rows, char *const title, int const title_size)
{
	bust_menu_source files[BUST_MENU_FILES];
	int const count = name ? bust_menu_files(name, files) : 0;
	if (!count) {
		return -1;
	}
	bdat const *const f = files[0].f;
	int const head = bdat_section(f, "menu");
	if (title) {
		text_of(f, head, "title", 0, title, (size_t)title_size);
	}
	int n = file_rows(f, name, ctx, rows, 0);
	if (n < 0) {
		return 0;
	}
	bool tabs = false, has_back = false;
	for (int i = 0; i < n; i++) {
		tabs = tabs || rows[i].kind == BUST_PAGE_TAB;
	}
	for (int i = 1; i < count; i++) {
		int at = n;
		if (tabs && at < BUST_PAGE_ROWS && files[i].mod) {   /* a mod that says no tab has one of its name (without rows it is not shown) */
			memset(&rows[at], 0, sizeof rows[at]);
			rows[at].setting = -1;
			rows[at].kind = BUST_PAGE_TAB;
			snprintf(rows[at++].label, sizeof rows[0].label, "%.*s", (int)sizeof rows[0].label - 1, files[i].mod);
		}
		at = file_rows(files[i].f, name, ctx, rows, at);
		n = at < 0 ? n : at;   /* a wrong extension adds nothing */
	}
	/* a BACK row, last, only where the page asks for one (back = TEXT: its label): the bottom bar's button is the page's BACK */
	for (int i = 0; i < n; i++) {
		has_back |= rows[i].kind == BUST_PAGE_ACTION && !strcmp(rows[i].action, "back");
	}
	char back[BUST_PAGE_TEXT] = "";
	bdat_text(f, head, "back", back, sizeof back);
	if (!has_back && back[0] && strcmp(back, "false") && n < BUST_PAGE_ROWS) {
		bust_page_row *const r = &rows[n++];
		memset(r, 0, sizeof *r);
		r->setting = -1;
		r->kind = BUST_PAGE_ACTION;
		r->enabled = true;
		snprintf(r->action, sizeof r->action, "back");
		snprintf(r->label, sizeof r->label, "%s", back);
	}
	return n;
}

bool bust_script_story_order(f32 place[BUST_ROSTER_MAX], f32 *const spread, f32 *const custom_weight)
{
	bdat const *const f = bust_data_file("story_order");
	if (!f) {
		return false;
	}
	char t[32];
	int const order = bdat_section(f, "order");
	if (bdat_text(f, order, "spread", t, sizeof t)) {
		*spread = strtof(t, NULL);
	}
	if (bdat_text(f, order, "custom_weight", t, sizeof t)) {
		*custom_weight = strtof(t, NULL);
	}
	int const sec = bdat_section(f, "place");
	for (int i = 0; i < bdat_rows(f, sec); i++) {
		char code[8];
		bdat_row_text(f, sec, i, 0, code, sizeof code);
		bdat_row_text(f, sec, i, 1, t, sizeof t);
		int const id = bust_roster_id(code);
		if (id >= 0 && id < BUST_ROSTER_MAX) {
			place[id] = strtof(t, NULL);
		}
	}
	return true;
}

int bust_art_entries(char const *key, char *archive, size_t n, u32 *entries, int max)
{
	char const *const sets[2] = { bust_art_ja() ? "art/ja" : NULL, "art/intl" };
	for (int k = 0; k < 2; k++) {
		bdat const *const f = sets[k] ? bust_asset_file(sets[k]) : NULL;
		int const sec = f ? bdat_section(f, "art") : -1;
		if (sec < 0 || !bdat_has(f, sec, key)) {
			continue;
		}
		char t[96];
		if (!bdat_text_at(f, sec, key, 0, t, sizeof t) || !strcmp(t, "none")) {
			return 0;
		}
		if (archive && n) {
			snprintf(archive, n, "%s", t);
		}
		int const count = bdat_count(f, sec, key);
		int got = 0;
		for (int i = 1; i < count; i++) {
			if (got >= max) {
				break;
			}
			if (!bdat_text_at(f, sec, key, i, t, sizeof t)) {
				break;
			}
			char *end;
			long const v = strtol(t, &end, 0);
			if (*end || v < 0) {
				break;
			}
			entries[got++] = (u32)v;
		}
		return got;
	}
	return 0;
}

bool bust_art_entry(char const *const key, int i, char *const archive, size_t const n, u32 *const entry)
{
	u32 e[64];
	int const count = bust_art_entries(key, archive, n, e, 64);
	if (i < 0 || i >= count) {
		return false;
	}
	*entry = e[i];
	return true;
}

bust_archive *bust_art_archive(bust_assets *const a, char const *const key, int i, u32 *const entry)
{
	char archive[64];
	return a && bust_art_entry(key, i, archive, sizeof archive, entry) ? bust_assets_archive(a, archive) : NULL;
}

int bust_art_ints(char const *key, int *out, int max)
{
	char const *const sets[2] = { bust_art_ja() ? "art/ja" : NULL, "art/intl" };
	for (int k = 0; k < 2; k++) {
		bdat const *const f = sets[k] ? bust_asset_file(sets[k]) : NULL;
		int const sec = f ? bdat_section(f, "art") : -1;
		if (sec < 0 || !bdat_has(f, sec, key)) {
			continue;
		}
		s64 v[16];
		int const n = bdat_ints(f, sec, key, v, 16);
		int got = 0;
		for (int i = 0; i < n; i++) {
			if (got >= max) {
				break;
			}
			out[got++] = (int)v[i];
		}
		return got;
	}
	return 0;
}

char const *bust_text(char const *id)
{
	enum { SLOTS = 1024 };
	typedef struct { char text[64]; char id[]; } text_row;
	static text_row *slot[SLOTS];   /* a row an id asked for, kept: what was returned stays valid */
	if (!id) {
		return "";
	}
	u32 h = 2166136261u;
	for (char const *c = id; *c; c++) {
		h = (h ^ (u8)*c) * 16777619u;
	}
	for (int probe = 0; probe < SLOTS; probe++) {
		int const k = (int)((h + (u32)probe) & (SLOTS - 1));
		if (slot[k] && !strcmp(slot[k]->id, id)) {
			return slot[k]->text;
		}
		if (slot[k]) {
			continue;
		}
		size_t const id_size = strlen(id) + 1;
		slot[k] = bust_alloc(sizeof *slot[k] + id_size);
		if (!slot[k]) {
			return id;
		}
		memcpy(slot[k]->id, id, id_size);
		snprintf(slot[k]->text, sizeof slot[k]->text, "%s", id);
		bdat const *const f = bust_data_file("text");
		int const sec = f ? bdat_section(f, "text") : -1;
		bool found = false;
		int const nrows = sec >= 0 ? bdat_rows(f, sec) : 0;
		for (int i = 0; i < nrows; i++) {
			if (found) {
				break;
			}
			char name[48];
			if (bdat_row_text(f, sec, i, 0, name, sizeof name) && !strcmp(name, id)) {
				found = bdat_row_text(f, sec, i, 1, slot[k]->text, sizeof slot[k]->text);
			}
		}
		if (!found) {
			bust_warnf("text: no %s in scripts/data/text.bdat\n", id);
		}
		return slot[k]->text;
	}
	return id;
}

bool bust_script_help(char const *const screen, char const *const key, char *const out, int const out_size)
{
	bdat const *const f = bust_menu_file("help");
	if (!f || !screen || out_size <= 0) {
		return false;
	}
	int const sec = bdat_section(f, "help");
	int any = -1;
	char s[32], k[48];
	for (int i = 0; i < bdat_rows(f, sec); i++) {
		bdat_row_text(f, sec, i, 0, s, sizeof s);
		if (strcmp(s, screen)) {
			continue;
		}
		bdat_row_text(f, sec, i, 1, k, sizeof k);
		if (key && !strcmp(k, key)) {
			return bdat_row_text(f, sec, i, 2, out, (size_t)out_size);
		}
		if (!strcmp(k, "*")) {
			any = i;
		}
	}
	return any >= 0 && bdat_row_text(f, sec, any, 2, out, (size_t)out_size);
}
