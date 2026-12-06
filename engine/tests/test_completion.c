/* test_completion.c — a save slot's completion (app/completion.h): unknown without the disc's set, the built-in formula
 * with it (0 fresh, 100 only with every dancer cleared, a lock's point once open), and a mod's completion.lua over it (its
 * nil leaves the built-in). The mod is written under build/ ($BUST_MODS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/ascifont.h"
#include "../src/app/completion.h"
#include "../src/app/paths.h"
#include "../src/app/slots.h"
#include "../src/script/content.h"
#include "../src/script/mod_files.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void put(char const *const path, char const *const text)
{
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", path);
	char *const slash = strrchr(dir, '/');
	if (slash) {
		*slash = 0; bust_make_dirs(dir);
	}
	FILE *const f = fopen(path, "w");
	if (f) {
		fputs(text, f); fclose(f);
	}
}

int main(int const argc, char **const argv)
{
	printf("test: the slots' completion\n");
	static bust_progress g;
	memset(&g, 0, sizeof g);
	CHECK(!bust_completion_disc_set() && bust_completion_percent(&g) == -1, "no content: unknown");
	bust_assets *const as = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!as) {
		printf("no disc; skipped\n%s\n", failures ? "FAILURES" : "OK"); return failures != 0;
	}
	char const *const root = "build/test_completion";
	char p[1200];
	setenv("BUST_MODS", root, 1);
	snprintf(p, sizeof p, "%s/m/mod.bdat", root);
	put(p, "[mod]\nname = \"Completion\"\nversion = 1\n");
	snprintf(p, sizeof p, "%s/m/completion.lua", root);
	/* nil (the built-in) until a song is played; then the cleared dancers' share as the mod counts it, plus a check of
	 * the argument's shape */
	put(p, "return function(c)\n"
		"  if c.songs_played == 0 then return nil end\n"
		"  if not c.disc or c.stages < 12 or #c.dancers < 14 or c.dancers[1].code == nil then return 1 end\n"
		"  local n = 0\n"
		"  for _, d in ipairs(c.dancers) do if d.cleared then n = n + 1 end end\n"
		"  return 50 + n\n"
		"end\n");
	bust_modfiles_reset();
	CHECK(bust_content_ensure_default(as), "the content loads");
	CHECK(bust_completion_disc_set(), "the disc's set is there");
	{   /* the list's fonts (2 the labels, 1 the values) draw every character a name holds and the percentage */
		char miss[64] = "";
		for (int c = 0x21; c < 0x7f; c++) {
			if ((bust_slot_name_char(c) == c && !bust_ascifont_has(c, 2)) ||
				((c == '%' || c == '?' || c == '/' || (c >= '0' && c <= '9')) && !bust_ascifont_has(c, 1))) {
				snprintf(miss + strlen(miss), sizeof miss - strlen(miss), "%c", c);
			}
		}
		CHECK(!miss[0], "the fonts lack \"%s\"", miss);
	}
	int locks = 0;
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		bust_char_def const *const cd = bust_content_character_id(i);
		locks += cd && (cd->needs_clear >= 0 || cd->needs_unlock >= 0);
	}
	int const have = BUST_ROSTER_DISC + locks;
	printf("  %d dancers, %d with a lock: %d points\n", BUST_ROSTER_DISC, locks, have);
	bust_records_init(&g.records);
	CHECK(bust_completion_percent(&g) == 0, "a fresh slot is 0%% (%d)", bust_completion_percent(&g));
	g.records.cleared[0] = 1;
	CHECK(bust_completion_percent(&g) == 100 / have, "one dancer cleared (%d)", bust_completion_percent(&g));
	g.records.clear_a = g.records.clear_b = g.records.unlock5 = g.records.unlock3 = 1;
	int open = 0;
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		bust_char_def const *const cd = bust_content_character_id(i);
		open += cd && (cd->needs_clear >= 0 || cd->needs_unlock >= 0) && bust_records_dancer_open(&g.records, i);
	}
	CHECK(open == locks && bust_completion_percent(&g) == (1 + locks) * 100 / have, "every lock open (%d)", bust_completion_percent(&g));
	for (int i = 0; i < BUST_ROSTER_DISC - 1; i++) {
		g.records.cleared[i] = 1;
	}
	CHECK(bust_completion_percent(&g) < 100, "one dancer short of 100 (%d)", bust_completion_percent(&g));
	g.records.cleared[BUST_ROSTER_DISC - 1] = 1;
	CHECK(bust_completion_percent(&g) == 100, "every dancer cleared: 100%% (%d)", bust_completion_percent(&g));
	g.songs_played = 3;
	CHECK(bust_completion_percent(&g) == 50 + BUST_ROSTER_DISC, "the mod's formula (%d)", bust_completion_percent(&g));
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
