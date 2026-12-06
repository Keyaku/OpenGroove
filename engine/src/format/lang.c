/* lang.c — the disc's language. */
#include "lang.h"

#include <stdio.h>
#include <string.h>

static int g_lang;
static bust_path_alias const *g_alias;   /* an unlocalised edition's names; NULL: the locale letters */
static int g_alias_count;

void bust_lang_set_unlocalised(bust_path_alias const *const alias, int const count)
{
	g_alias = alias;
	g_alias_count = alias ? count : 0;
}

static int g_text;   /* the text's language: g_lang, or BUST_LANG_JAPANESE */

int bust_lang(void) { return g_lang; }
void bust_lang_set(int const lang)
{
	g_lang = lang >= 0 && lang < BUST_LANGS ? lang : 0;
	if (g_text != BUST_LANG_JAPANESE) {
		g_text = g_lang;
	}
}
char bust_lang_letter(void) { return "EFGIS"[g_lang]; }
void bust_lang_choose(int const choice)
{
	g_text = choice >= 0 && choice < BUST_LANG_CHOICES ? choice : 0;
	g_lang = g_text == BUST_LANG_JAPANESE ? 0 : g_text;
}
int bust_lang_text(void) { return g_text; }
char bust_lang_text_letter(void) { return "EFGISJ"[g_text]; }

char const *bust_lang_name(int const choice)
{
	static char const *const names[BUST_LANG_CHOICES] = { "ENGLISH", "FRANC|AIS", "DEUTSCH", "ITALIANO", "ESPAN{OL",   /* the menu font's cedilla and tilde (app/ascifont.c) */
		"\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e" };   /* Japanese: drawn in DotGothic16 (app/ascifont.c) */
	return choice >= 0 && choice < BUST_LANG_CHOICES ? names[choice] : names[0];
}

static char const *unlocalised_path(char *const buf, size_t const n, char const *const path)
{
	for (int i = 0; i < g_alias_count; i++) {
		size_t const k = strlen(g_alias[i].english);
		bool const dir = g_alias[i].english[k - 1] == '/';
		if (dir ? strncmp(path, g_alias[i].english, k) : strcmp(path, g_alias[i].english)) {
			continue;
		}
		if (snprintf(buf, n, "%s%s", g_alias[i].name, path + k) >= (int)n) {
			return path;
		}
		return buf;
	}
	/* the EXE's own paths are lower case ("stage\ST_FRIE.DFS"); the disc's names are upper case */
	size_t const len = strlen(path);
	if (len >= n) {
		return path;
	}
	for (size_t i = 0; i <= len; i++) {
		buf[i] = (path[i] >= 'a' && path[i] <= 'z') ? (char)(path[i] - 32) : path[i];
	}
	return strcmp(buf, path) ? buf : path;
}

char const *bust_lang_path(char *const buf, size_t const n, char const *const path)
{
	if (path && g_alias) {
		return unlocalised_path(buf, n, path);
	}
	if (!g_lang || !path) {
		return path;
	}
	size_t const len = strlen(path);
	size_t at = 0;
	if (!strncmp(path, "PLAYER1E/", 9) || !strncmp(path, "PLAYER3E/", 9)) {
		at = 7;
	} else if (!strncmp(path, "STAGEE/", 7)) {
		at = 5;
	} else if (!strncmp(path, "DFS1/", 5) && len > 11 && path[len - 6] == '_' && path[len - 5] == 'E' && path[len - 4] == '.'
		&& (!strcmp(path + len - 3, "DFS") || !strcmp(path + len - 3, "BPE"))) {
		at = len - 5;
	}
	if (!at || len >= n) {
		return path;
	}
	memcpy(buf, path, len + 1);
	buf[at] = bust_lang_letter();
	return buf;
}
