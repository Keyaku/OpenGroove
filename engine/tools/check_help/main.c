/* check_help — the build's check of the menus' help texts (scripts/data/menus/help.bdat), in the port's small font
 * (app/ui_font.h), in both places the help shows: the box of a screen without the bar (BUST_FE_HELP_LINES lines, 478 pixels)
 * and the bar's middle at its narrowest (BAR_LINES lines, BAR_W: a 4:3 frame between the bar's widest buttons, German's
 * CONFIRM and BACK, measured). One that does not fit is reported as a compiler-style warning
 * (file:line: warning: ...), and the game cuts it with "..." at run time. Each language file given (lang/<letter>_text.txt)
 * has each text's translation checked the same way, and a text it does not translate is reported.
 *   check_help <help.bdat> [lang/f_text.txt ...] */
#include <stdio.h>
#include <string.h>

#include "../../src/app/frontend_draw.h"
#include "../../src/app/ui_font.h"

enum { TEXT_W = 488 - 2 * 5, BAR_W = 188, BAR_LINES = 4 };

/* The line's last quoted string: the text (the screen and the row come first). */
static bool last_quoted(char const *const line, char *const out, size_t const n)
{
	char const *const q = strrchr(line, '"');
	if (!q) {
		return false;
	}
	char const *p = q - 1;
	while (p >= line && *p != '"') {
		p--;
	}
	if (p < line) {
		return false;
	}
	size_t len = (size_t)(q - p - 1);
	if (len >= n) {
		len = n - 1;
	}
	memcpy(out, p + 1, len);
	out[len] = 0;
	return true;
}

/* The translation of `text` in a language file (KEY=TEXT lines), or NULL; written into out. */
static char const *translation(char const *const path, char const *text, char *const out, size_t const n)
{
	FILE *const f = fopen(path, "r");
	if (!f) {
		return NULL;
	}
	char line[1024];
	char const *found = NULL;
	while (!found && fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *const eq = strchr(line, '=');
		if (!eq || line[0] == '#') {
			continue;
		}
		*eq = 0;
		if (!strcmp(line, text) && eq[1]) {
			snprintf(out, n, "%s", eq + 1); found = out;
		}
	}
	fclose(f);
	return found;
}

/* The text in the box and in the bar; a warning naming `where` (the file and line, the language) for each that overflows. */
static void check(char const *const where, char const *text)
{
	char lines[BUST_FE_HELP_LINES][BUST_UI_LINE_MAX];
	bool over = false;
	bust_ui_text_wrap(text, TEXT_W, lines, BUST_FE_HELP_LINES, &over);
	if (over) {
		printf("%s: warning: the help text overflows the box's %d lines (the game cuts it with \"...\")\n", where, BUST_FE_HELP_LINES);
	}
	char bl[BAR_LINES][BUST_UI_LINE_MAX];
	bool bover = false;
	bust_ui_text_wrap(text, BAR_W, bl, BAR_LINES, &bover);
	if (bover) {
		printf("%s: warning: the help text overflows the bar's %d lines at its narrowest (%d px; the game cuts it)\n", where, BAR_LINES, BAR_W);
	}
}

int main(int const argc, char **const argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: check_help <help.bdat>\n"); return 2;
	}
	FILE *const f = fopen(argv[1], "r");
	if (!f) {
		fprintf(stderr, "check_help: cannot open %s\n", argv[1]); return 2;
	}
	char line[1024], text[1024];
	int no = 0;
	while (fgets(line, sizeof line, f)) {
		no++;
		char const *p = line;
		while (*p == ' ' || *p == '\t') {
			p++;
		}
		if (*p == '#' || *p == '[' || *p == '\n' || !*p) {
			continue;
		}
		if (!last_quoted(p, text, sizeof text)) {
			continue;
		}
		char where[1200];
		snprintf(where, sizeof where, "%s:%d", argv[1], no);
		check(where, text);
		for (int k = 2; k < argc; k++) {
			char tr[1024];
			char const *base = strrchr(argv[k], '/');
			base = base ? base + 1 : argv[k];
			snprintf(where, sizeof where, "%s:%d (%.1s)", argv[1], no, base);
			if (translation(argv[k], text, tr, sizeof tr)) {
				check(where, tr);
			} else {
				printf("%s: warning: no translation in %s\n", where, argv[k]);
			}
		}
	}
	fclose(f);
	return 0;
}
