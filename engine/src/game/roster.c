/* roster.c — the dancers and their disc files. */
#include "roster.h"

#include <stdio.h>
#include <string.h>

#include "../script/content.h"

/* The codes are content: the EXE's character file tables name each dancer's files (script/content.c reads them into
 * the dancers/<code>.bdat files), and bust_roster_set_code fills them in as the content loads. Empty until then. */
char bust_roster_codes_store[BUST_ROSTER_MAX][8];
#define g_codes bust_roster_codes_store
static int g_count;

void bust_roster_set_code(int const id, char const *const code)
{
	if (id < 0 || id >= BUST_ROSTER_MAX) {
		return;
	}
	snprintf(g_codes[id], sizeof g_codes[id], "%s", code ? code : "");
	g_count = 0;
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		if (g_codes[i][0]) {
			g_count = i + 1;
		}
	}
}

int bust_roster_count(void) { return g_count; }
bool bust_roster_has(int const id) { return id >= 0 && id < BUST_ROSTER_MAX && g_codes[id][0] != 0; }

int bust_roster_id(char const *const code)
{
	if (!code) {
		return -1;
	}
	for (int i = 0; i < g_count; i++) {
		if (bust_roster_codes[i][0] && !strcmp(bust_roster_codes[i], code)) {
			return i;
		}
	}
	return -1;
}

int bust_roster_selector(int const id, int const costume)
{
	return (id & 0xf) | (costume ? 0x10 : 0);
}

/* The files are content: the EXE's file tables, read through the registry (script/content.h). */
bool bust_roster_path(char *const out, size_t const out_size, int const id, int const side, int const costume,
	bool const texture)
{
	bust_content const *const c = bust_content_get();
	if (!out || id < 0 || id >= BUST_ROSTER_MAX || !c->loaded) {
		return false;
	}
	bust_char_def const *const d = bust_content_dancer(c, id);
	snprintf(out, out_size, "%s", texture ? d->texture[costume ? 1 : 0][side ? 1 : 0] : d->mesh[costume ? 1 : 0][side ? 1 : 0]);
	return out[0] != 0;
}
