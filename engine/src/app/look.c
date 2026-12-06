/* look.c — see look.h. */
#include "look.h"

#include <stdio.h>
#include <string.h>

#include "../script/bdat.h"
#include "../script/layout.h"
#include "../script/menu.h"

void bust_look_named(bust_look *const l, char const *const name)
{
	memset(l, 0, sizeof *l);
	snprintf(l->name, sizeof l->name, "%s", name ? name : "");
}

/* What one of the menu's files says of its look. */
static void take_file(bust_look *const l, bdat const *const f)
{
	int const head = bdat_section(f, "menu");
	bool ok = true;
	if (head < 0 || !bust_menu_condition(f, head, "visible", NULL, false, &ok)) {
		return;
	}
	bdat_text(f, head, "look", l->name, sizeof l->name);
	bdat_text(f, head, "style", l->style, sizeof l->style);
	int const sec = bdat_section(f, "look"), keys = sec >= 0 ? bdat_keys(f, sec) : 0;
	for (int i = 0; i < keys; i++) {
		char key[sizeof l->own[0].key];
		s64 v[BUST_LOOK_VALUES];
		int const n = bdat_key_ints(f, sec, i, v, BUST_LOOK_VALUES);
		if (!bdat_key_name(f, sec, i, key, sizeof key) || n <= 0) {
			continue;
		}
		int at = 0;
		while (at < l->count && strcmp(l->own[at].key, key)) {
			at++;
		}
		if (at == BUST_LOOK_KEYS) {
			continue;
		}
		memset(&l->own[at], 0, sizeof l->own[at]);
		memcpy(l->own[at].key, key, sizeof key);
		for (int k = 0; k < n && k < BUST_LOOK_VALUES; k++) {
			l->own[at].v[k] = (s16)v[k];
		}
		l->count += at == l->count;
	}
}

void bust_look_of_menu(bust_look *const l, char const *const menu)
{
	bust_look_named(l, NULL);
	bust_menu_source files[BUST_MENU_FILES];
	int const n = menu ? bust_menu_files(menu, files) : 0;
	for (int i = 0; i < n; i++) {
		take_file(l, files[i].f);
	}
}

s16 const *bust_look_opt(bust_look const *const l, char const *const key, int *const n)
{
	if (n) {
		*n = 0;
	}
	if (!l) {
		return NULL;
	}
	for (int i = 0; i < l->count; i++) {
		if (!strcmp(l->own[i].key, key)) {
			if (n) {
				*n = BUST_LOOK_VALUES;
			}
			return l->own[i].v;
		}
	}
	if (!l->name[0]) {
		return NULL;
	}
	char full[64] = "look_";   /* "look_<name>.<key>", put together by hand: a style asks for several a row */
	size_t const nl = strlen(l->name), kl = strlen(key);
	if (5 + nl + 1 + kl >= sizeof full) {
		return NULL;
	}
	memcpy(full + 5, l->name, nl);
	full[5 + nl] = '.';
	memcpy(full + 6 + nl, key, kl + 1);
	return bust_lay_quiet(full, n);
}

s16 const *bust_look_v(bust_look const *const l, char const *const key)
{
	s16 const *const v = bust_look_opt(l, key, NULL);   /* the layout's values are zeros past their own too */
	return v ? v : bust_layvf("list.%s", key);
}
