/* settings_console.c — see settings_console.h. */
#include "settings_console.h"

#include <stdio.h>
#include <string.h>

#include "option_page.h"

/* The settings SYSTEM lists now, by row; their count. */
static int system_rows(bust_option_ctx const *const c, int out[BUST_PAGE_ROWS])
{
	bust_page_row *const rows = bust_calloc(BUST_PAGE_ROWS, sizeof *rows);
	bust_page_ctx const ctx = { false };
	char title[BUST_PAGE_TEXT];
	int const count = rows ? bust_option_page_rows("system", c, &ctx, rows, title, (int)sizeof title) : 0;
	int n = 0;
	for (int i = 0; i < count; i++) {
		if (rows[i].setting >= 0) {
			out[n++] = rows[i].setting;
		}
	}
	bust_free(rows);
	return n;
}

/* A value's text as typed: letters, digits and ':' alone, lower case ("PS1 (ORIGINAL)" -> "ps1original"). */
static void console_norm(char const *s, char *const out, size_t n)
{
	size_t k = 0;
	while (s && *s && k + 1 < n) {
		char c = *s;
		if (c >= 'A' && c <= 'Z') {
			c = (char)(c - 'A' + 'a');
		}
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ':') {
			out[k++] = c;
		}
		s++;
	}
	out[k] = 0;
}

/* The row's value in force, as console_norm writes it. */
static void row_norm(bust_option_ctx const *const c, int const row, char *const out, size_t const n)
{
	char v[96];
	bust_option_text(c, row, -1, v, sizeof v);
	bust_option_plain(v, sizeof v);
	console_norm(v, out, n);
}

bool bust_settings_row_is(bust_settings const *const s, int const row, char const *const value)
{
	if (!s || row < 0 || row >= BUST_SETTING_ROW_COUNT || !value) {
		return false;
	}
	bust_rebind rebind;
	bust_rebind_default(&rebind);
	bust_option_ctx const c = { (bust_settings *)s, s, NULL, &rebind, NULL };   /* read alone */
	char want[96], have[96];
	console_norm(value, want, sizeof want);
	row_norm(&c, row, have, sizeof have);
	return !strcmp(have, want);
}

bool bust_settings_row_locked(bust_settings const *const s, int const row)
{
	if (!s || row < 0 || row >= BUST_SETTING_ROW_COUNT) {
		return true;
	}
	bust_rebind rebind;
	bust_rebind_default(&rebind);
	bust_option_ctx const c = { (bust_settings *)s, s, NULL, &rebind, NULL };   /* read alone */
	return bust_option_lock(&c, row) != NULL;
}

int bust_settings_row_set(bust_settings *const s, int const row, char const *const value)
{
	if (!s || row < 0 || row >= BUST_SETTING_ROW_COUNT || !value) {
		return -1;
	}
	bust_rebind rebind;
	bust_rebind_default(&rebind);
	bust_option_ctx const c = { s, s, NULL, &rebind, NULL };
	char want[96], have[96], first[96];
	console_norm(value, want, sizeof want);
	row_norm(&c, row, first, sizeof first);
	if (!strcmp(first, want)) {
		return 0;
	}
	if (bust_option_lock(&c, row)) {
		return -1;
	}
	/* step through the row's choices until its text is the one asked for; back where it was when none is */
	for (int i = 0; i < 64; i++) {
		bust_option_step(&c, row, 1);
		row_norm(&c, row, have, sizeof have);
		if (!strcmp(have, want)) {
			return 1;
		}
		if (!strcmp(have, first)) {
			break;
		}
	}
	return -1;
}

int bust_settings_console(bust_settings *s, char const *const name, char const *const value, char *const out, size_t n)
{
	if (n) {
		out[0] = 0;
	}
	if (!s) {
		snprintf(out, n, "system: no settings"); return -1;
	}
	bust_rebind rebind;
	bust_rebind_default(&rebind);
	bust_option_ctx const c = { s, s, NULL, &rebind, NULL };
	int e[BUST_PAGE_ROWS];
	int const ne = system_rows(&c, e);
	char v[96];
	size_t k = 0;
	/* `system changes [apply|revert]`: the console's changes are for the run until applied (bust_settings_hold) */
	if (name && !strcmp(name, "changes")) {
		if (!value) {
			snprintf(out, n, "system changes: %s", bust_settings_held(s) ? "for this run (apply or revert)" : "none");
		} else if (!strcmp(value, "apply")) {
			snprintf(out, n, "system changes: %s", bust_settings_held(s) ? "applied (saved with the settings)" : "none to apply");
			bust_settings_commit_held(s);
		} else if (!strcmp(value, "revert")) {
			snprintf(out, n, "system changes: %s", bust_settings_held(s) ? "reverted to the saved settings" : "none to revert");
			bust_settings_revert_held(s);
		} else {
			snprintf(out, n, "system changes: apply or revert"); return -1;
		}
		return 0;
	}
	if (!name) {   /* every row and its value */
		for (int i = 0; i < ne; i++) {
			bust_option_text(&c, e[i], -1, v, sizeof v);
			bust_option_plain(v, sizeof v);
			int const w = snprintf(out + k, k < n ? n - k : 0, "%s%s %s%s", k ? "\n" : "", bust_option_name(e[i]), v,
				bust_option_lock(&c, e[i]) ? " (locked)" : "");
			if (w > 0) {
				k += (size_t)w;
			}
		}
		return 0;
	}
	/* the row: its name, or the one row it begins */
	int row = -1, matches = 0;
	for (int i = 0; i < ne; i++) {
		char const *const rn = bust_option_name(e[i]);
		if (!strcmp(rn, name)) {
			row = e[i]; matches = 1; break;
		}
		if (!strncmp(rn, name, strlen(name))) {
			row = e[i]; matches++;
		}
	}
	if (matches != 1) {
		snprintf(out, n, "system: %s row '%s' (system lists them)", matches ? "more than one" : "no", name); return -1;
	}
	char const *const rn = bust_option_name(row);
	if (!value) {
		bust_option_text(&c, row, -1, v, sizeof v);
		bust_option_plain(v, sizeof v);
		snprintf(out, n, "%s %s%s", rn, v, bust_option_lock(&c, row) ? " (locked)" : "");
		return 0;
	}
	if (bust_option_lock(&c, row)) {
		snprintf(out, n, "system: %s is locked here", rn); return -1;
	}
	bust_settings_hold(s);   /* the change is for the run until `system changes apply` */
	if (row == BUST_SETTING_ROW_DEPTH && !strcmp(value, "buffer")) {   /* not offered on the page: the console's debug choice */
		bust_settings_set_depth(s, BUST_DEPTH_KIND_BUFFER);
	} else if (!strcmp(value, "next") || !strcmp(value, "+") || !strcmp(value, "prev") || !strcmp(value, "-")) {
		bust_option_step(&c, row, value[0] == 'n' || value[0] == '+' ? 1 : -1);
	} else if (bust_settings_row_set(s, row, value) < 0) {
		bust_option_text(&c, row, -1, v, sizeof v);
		bust_option_plain(v, sizeof v);
		snprintf(out, n, "system: %s has no value '%s' (now %s)", rn, value, v); return -1;
	}
	bust_option_text(&c, row, -1, v, sizeof v);
	bust_option_plain(v, sizeof v);
	snprintf(out, n, "%s %s", rn, v);
	return 1;
}

/* A value as the console offers it: lower case, spaces to '_', brackets dropped ("PS1 (ORIGINAL)" -> "ps1_original"). */
static void console_token(char const *s, char *const out, size_t n)
{
	size_t k = 0;
	while (s && *s && k + 1 < n) {
		char c = *s;
		if (c >= 'A' && c <= 'Z') {
			c = (char)(c - 'A' + 'a');
		}
		if (c == ' ') {
			if (k && out[k - 1] != '_') {
				out[k++] = '_';
			}
		} else if (c != '(' && c != ')') {
			out[k++] = c;
		}
		s++;
	}
	while (k && out[k - 1] == '_') {
		k--;
	}
	out[k] = 0;
}

int bust_settings_console_names(bust_settings const *const s, char const *const row_name, char (*names)[48], int const max)
{
	if (!s || max <= 0) {
		return 0;
	}
	bust_rebind rebind;
	bust_rebind_default(&rebind);
	bust_settings *const copy = bust_settings_clone(s);   /* no handler: nothing reaches the running game */
	if (!copy) {
		return 0;
	}
	bust_option_ctx const c = { copy, copy, NULL, &rebind, NULL };
	int e[BUST_PAGE_ROWS];
	int const ne = system_rows(&c, e);
	int n = 0;
	if (!row_name) {
		for (int i = 0; i < ne && n < max; i++) {
			snprintf(names[n++], 48, "%s", bust_option_name(e[i]));
		}
		bust_settings_destroy(copy);
		return n;
	}
	int row = -1;
	for (int i = 0; i < ne; i++) {
		row = !strcmp(bust_option_name(e[i]), row_name) ? e[i] : row;
	}
	if (row >= 0) {   /* the value in force first, then the others it may take (a locked row has the one) */
		char v[96];
		bust_option_text(&c, row, -1, v, sizeof v);
		bust_option_plain(v, sizeof v);
		console_token(v, names[n++], 48);
		int const now = bust_option_get(&c, row), count = bust_option_lock(&c, row) ? 0 : bust_option_count(&c, row);
		for (int k = 1; k <= count && n < max; k++) {
			int const at = ((now < 0 ? 0 : now) + k) % count;
			if (!bust_option_allows(&c, row, at)) {
				continue;
			}
			bust_option_text(&c, row, at, v, sizeof v);
			bust_option_plain(v, sizeof v);
			console_token(v, names[n], 48);
			bool seen = false;
			for (int j = 0; j < n; j++) {
				seen = seen || !strcmp(names[j], names[n]);
			}
			n += !seen;
		}
		for (int k = 0; k < 2 && n < max; k++) {
			snprintf(names[n++], 48, "%s", k ? "prev" : "next");
		}
	}
	bust_settings_destroy(copy);
	return n;
}
