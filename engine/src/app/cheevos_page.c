/* cheevos_page.c — see cheevos_page.h. */
#include "cheevos_page.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "translate.h"

enum { PAGE_LIST = 256 };

static bust_cheevos_app *g_app;
static bust_cheevos *g_client;             /* bust_cheevos_page_bind_client's, over g_app */
static bust_cheevos_app_state g_client_state;
static char const *g_note;                 /* bust_cheevos_page_note's */
static bool g_system_dialog, g_dialog;    /* the fields are the system's dialog's; a field's row asked for it */
static int g_edit;                         /* the field typed into: 1 the name, 2 the password; 0 none */
static char g_user[64], g_pass[128];
static bool g_login;                       /* LOG IN confirmed, not yet taken */
static bust_cheevos_achievement *g_list;   /* PAGE_LIST, made when a set is first listed */

/* The set read into g_list: its count, which may pass PAGE_LIST. */
static int list_read(bust_cheevos *const ra)
{
	if (!g_list) {
		g_list = bust_calloc(PAGE_LIST, sizeof *g_list);
	}
	return g_list ? bust_cheevos_achievements(ra, g_list, PAGE_LIST) : 0;
}

void bust_cheevos_page_bind(bust_cheevos_app *const c)
{
	g_app = c;
}

void bust_cheevos_page_bind_client(bust_cheevos *const ra, bust_cheevos_app_state const state)
{
	g_client = ra;
	g_client_state = state;
}

static bust_cheevos *source(void) { return g_client ? g_client : bust_cheevos_app_client(g_app); }
static bust_cheevos_app_state stands_at(void) { return g_client ? g_client_state : bust_cheevos_app_state_of(g_app); }

void bust_cheevos_page_note(char const *const why)
{
	g_note = why;
}

/* A text of the server's (a title, a user's name) as a label takes it: the menus' face is capitals, digits and plain
 * punctuation. */
static void label_of(char *const out, size_t const size, char const *const text)
{
	size_t n = 0;
	for (char const *p = text; *p && n + 1 < size; p++) {
		unsigned char const c = (unsigned char)*p;
		/* not the letters the menus' face draws as accents over the one before */
		out[n++] = c < 0x20 || c > 0x7e || strchr("&^~`{}|", c) ? ' ' : (char)toupper(c);
	}
	out[n] = 0;
}

static bust_page_row *row_add(bust_page_row *const rows, int *const n, int const max, bust_page_row_kind const kind, char const *const label)
{
	static bust_page_row spare;
	bust_page_row *const r = *n < max ? &rows[(*n)++] : &spare;
	memset(r, 0, sizeof(*r));
	r->setting = -1;
	r->kind = (u8)kind;
	r->enabled = kind != BUST_PAGE_HEADER;
	snprintf(r->label, sizeof(r->label), "%.*s", (int)sizeof(r->label) - 1, label);
	return r;
}

int bust_cheevos_page_rows_of(bust_cheevos *const ra, bust_cheevos_app_state const state, bust_page_row *const rows, int const max, char *const title,
	int const title_size)
{
	static char const *const stands[] = {
		[BUST_CHEEVOS_APP_OFF] = "NOT LOGGED IN",
		[BUST_CHEEVOS_APP_LOGGING_IN] = "LOGGING IN",
		[BUST_CHEEVOS_APP_LOGIN_FAILED] = "THE LOGIN FAILED",
		[BUST_CHEEVOS_APP_LOGGED_OUT] = "LOGGED OUT",
		[BUST_CHEEVOS_APP_NO_DISC] = "NO DISC YET",
		[BUST_CHEEVOS_APP_LOADING] = "ASKING FOR THE DISC'S ACHIEVEMENTS",
		[BUST_CHEEVOS_APP_NO_SET] = "THIS DISC HAS NO ACHIEVEMENTS",
	};
	if (title) {
		snprintf(title, (size_t)title_size, "RETROACHIEVEMENTS");
	}
	int n = 0;
	char text[96];
	bool const in = ra && state >= BUST_CHEEVOS_APP_NO_DISC;
	if (in) {
		/* the language's words, then the name: cut to the label's room, never inside the words */
		char name[40];
		label_of(name, sizeof(name), bust_cheevos_user(ra));
		char const *const as = bust_tr("LOGGED IN AS");
		int const room = BUST_PAGE_TEXT - 2 - (int)strlen(as);
		snprintf(text, sizeof(text), "%s %.*s", as, room > 0 ? room : 0, name);
		row_add(rows, &n, max, BUST_PAGE_HEADER, text);
	}
	if (state == BUST_CHEEVOS_APP_OFF || state == BUST_CHEEVOS_APP_LOGIN_FAILED || state == BUST_CHEEVOS_APP_LOGGED_OUT) {
		/* the login's fields: the name as typed, the password as stars, each in its box (page.h `field`) */
		char stars[BUST_PAGE_TEXT];
		size_t const typed = strlen(g_pass), shown = typed < sizeof(stars) - 1 ? typed : sizeof(stars) - 1;
		memset(stars, '*', shown);
		stars[shown] = 0;
		row_add(rows, &n, max, BUST_PAGE_HEADER, stands[state]);
		bust_page_row *r = row_add(rows, &n, max, BUST_PAGE_ACTION, "USER");
		/* the name's end, when it is longer than a row's text */
		size_t const from = strlen(g_user) > sizeof(r->value) - 1 ? strlen(g_user) - (sizeof(r->value) - 1) : 0;
		snprintf(r->value, sizeof(r->value), "%s", g_user + from);
		r->field = (u8)(g_edit == 1 ? 2 : 1);
		snprintf(r->action, sizeof(r->action), "ra_user");
		r = row_add(rows, &n, max, BUST_PAGE_ACTION, "PASSWORD");
		snprintf(r->value, sizeof(r->value), "%s", stars);
		r->field = (u8)(g_edit == 2 ? 2 : 1);
		snprintf(r->action, sizeof(r->action), "ra_pass");
		r = row_add(rows, &n, max, BUST_PAGE_ACTION, "LOG IN");
		r->gap = 1;
		r->enabled = g_user[0] && g_pass[0];
		snprintf(r->action, sizeof(r->action), "ra_login");
	} else if (state != BUST_CHEEVOS_APP_READY) {
		row_add(rows, &n, max, BUST_PAGE_HEADER, stands[state]);
	} else {
		int const count = list_read(ra);
		int const listed = count < PAGE_LIST ? count : PAGE_LIST;
		int earned = 0;
		for (int i = 0; i < listed; i++) {
			earned += g_list[i].unlocked;
		}
		snprintf(text, sizeof(text), "%d / %d %s", earned, count, bust_tr("EARNED"));
		row_add(rows, &n, max, BUST_PAGE_HEADER, text);
		if (g_note) {
			snprintf(text, sizeof(text), "NO UNLOCKS: %s", g_note);
			row_add(rows, &n, max, BUST_PAGE_HEADER, text);
		}
		/* LOG OUT keeps its row however long the set */
		for (int i = 0; i < listed && n < max - 1; i++) {
			char title[BUST_PAGE_TEXT];
			label_of(title, sizeof(title), g_list[i].title);
			bust_page_row *const r = row_add(rows, &n, max, BUST_PAGE_ACTION, title);
			r->marked = g_list[i].unlocked;
			snprintf(r->action, sizeof(r->action), "ra_%u", (unsigned)g_list[i].id);
			snprintf(r->help, sizeof(r->help), "ra_%u", (unsigned)g_list[i].id);
			if (g_list[i].unsupported) {
				r->enabled = false;
				r->lock = "The engine does not serve the memory this achievement reads: it cannot be earned here.";
			}
		}
	}
	if (in) {
		bust_page_row *const r = row_add(rows, &n, max, BUST_PAGE_ACTION, "LOG OUT");
		r->gap = 1;
		snprintf(r->action, sizeof(r->action), "ra_logout");
		snprintf(r->confirm[0], sizeof(r->confirm[0]), "LOG OUT?");
		snprintf(r->confirm[1], sizeof(r->confirm[1]), "THE KEPT LOGIN IS DELETED");
	}
	return n;
}

int bust_cheevos_page_rows(bust_page_row *const rows, int const max, char *const title, int const title_size)
{
	return bust_cheevos_page_rows_of(source(), stands_at(), rows, max, title, title_size);
}

bool bust_cheevos_page_run(char const *const action)
{
	if (strncmp(action, "ra_", 3)) {
		return false;
	}
	if (!strcmp(action, "ra_logout")) {
		bust_cheevos_app_logout(g_app);
	} else if (g_system_dialog && (!strcmp(action, "ra_user") || !strcmp(action, "ra_pass"))) {
		g_dialog = true;   /* both fields in the system's own dialog, which its password managers fill */
	} else if (!strcmp(action, "ra_user")) {
		g_edit = g_edit == 1 ? 0 : 1;   /* a second confirm ends the typing */
	} else if (!strcmp(action, "ra_pass")) {
		g_edit = g_edit == 2 ? 0 : 2;
	} else if (!strcmp(action, "ra_login")) {
		g_edit = 0;
		g_login = g_user[0] && g_pass[0];
	} else {
		bust_cheevos_app_show(g_app, (u32)strtoul(action + 3, NULL, 10));
	}
	return true;
}

int bust_cheevos_page_typing(void)
{
	return g_edit;
}

bool bust_cheevos_page_type(char const *const text, bool const backspace, bool const enter, bool const escape)
{
	if (!g_edit) {
		return false;
	}
	char *const field = g_edit == 1 ? g_user : g_pass;
	size_t const room = g_edit == 1 ? sizeof(g_user) : sizeof(g_pass);
	size_t n = strlen(field);
	for (char const *p = text ? text : ""; *p; p++) {
		unsigned char const c = (unsigned char)*p;
		/* a name is plain letters and digits; a password takes anything typed, a space too */
		if (g_edit == 1 ? c > 0x20 && c < 0x7f : c >= 0x20) {
			if (n + 1 < room) {
				field[n++] = (char)c;
				field[n] = 0;
			}
		}
	}
	if (backspace && n > 0) {
		do {   /* a whole character of the password's UTF-8 */
			n--;
		} while (n > 0 && ((unsigned char)field[n] & 0xc0) == 0x80);
		field[n] = 0;
	}
	if (enter) {
		g_edit = g_edit == 1 ? 2 : 0;
	} else if (escape) {
		g_edit = 0;
	}
	return (text && *text) || backspace || enter || escape;
}

void bust_cheevos_page_set_system_dialog(bool const on) { g_system_dialog = on; }

bool bust_cheevos_page_take_dialog(char user[64])
{
	bool const asked = g_dialog;
	g_dialog = false;
	if (asked) {
		snprintf(user, 64, "%s", g_user);
	}
	return asked;
}

void bust_cheevos_page_set_login(char const *const user, char const *const password)
{
	g_edit = 0;
	g_user[0] = 0;
	size_t n = 0;
	for (char const *p = user ? user : ""; *p; p++) {   /* a name as typed here takes it: no space, no control character */
		unsigned char const c = (unsigned char)*p;
		if (c > 0x20 && c < 0x7f && n + 1 < sizeof(g_user)) {
			g_user[n++] = (char)c;
		}
	}
	g_user[n] = 0;
	snprintf(g_pass, sizeof(g_pass), "%s", password ? password : "");
	g_login = g_user[0] && g_pass[0];
}

void bust_cheevos_page_leave(void)
{
	g_dialog = false;
	g_edit = 0;
	g_login = false;
	memset(g_pass, 0, sizeof(g_pass));
	bust_free(g_list);
	g_list = NULL;
}

bool bust_cheevos_page_take_login(char user[64], char password[128])
{
	if (!g_login) {
		return false;
	}
	g_login = false;
	memcpy(user, g_user, sizeof(g_user));
	memcpy(password, g_pass, sizeof(g_pass));
	memset(g_pass, 0, sizeof(g_pass));
	return true;
}

bool bust_cheevos_page_help(char const *const key, char *const text, int const size)
{
	bust_cheevos *const ra = source();
	if (!ra || !key || strncmp(key, "ra_", 3) || !isdigit((unsigned char)key[3]) || !bust_cheevos_loaded(ra)) {
		return false;
	}
	u32 const id = (u32)strtoul(key + 3, NULL, 10);
	int const n = list_read(ra);
	for (int i = 0; i < n && i < PAGE_LIST; i++) {
		if (g_list[i].id == id) {
			snprintf(text, (size_t)size, "%s (%u)", g_list[i].text, (unsigned)g_list[i].points);
			return true;
		}
	}
	return false;
}

u32 bust_cheevos_page_fold(u32 h)
{
	bust_cheevos *const ra = source();
	int const state = (int)stands_at();
	h = bust_fnv(h, &state, sizeof(state));
	h = g_note ? bust_fnv(h, g_note, strlen(g_note)) : h;
	int const typed[3] = { g_edit, (int)strlen(g_pass), g_login };
	h = bust_fnv(h, typed, sizeof(typed));
	h = bust_fnv(h, g_user, sizeof(g_user));
	if (state == BUST_CHEEVOS_APP_READY) {
		int const n = list_read(ra);
		for (int i = 0; i < n && i < PAGE_LIST; i++) {
			u32 const of[2] = { g_list[i].id, g_list[i].unlocked };
			h = bust_fnv(h, of, sizeof(of));
		}
	}
	return h;
}
