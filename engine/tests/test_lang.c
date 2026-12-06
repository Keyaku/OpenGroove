/* test_lang.c — the disc's language: the path mapping, the EXE's per-language tables, the setting's file. */
#include <stdio.h>
#include <string.h>

#include "../src/app/practice_screen.h"
#include "../src/app/settings.h"
#include "../src/format/assets.h"
#include "../src/format/lang.h"
#include "../src/game/exe.h"
#include "../src/game/pause.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void path(int const lang, char const *const in, char const *const want)
{
	char buf[300];
	bust_lang_set(lang);
	char const *const got = bust_lang_path(buf, sizeof buf, in);
	CHECK(!strcmp(got, want), "language %d: %s -> %s, expected %s", lang, in, got, want);
}

int main(int const argc, char **const argv)
{
	printf("test: the disc's language\n");
	path(0, "STAGEE/ST_FRIE.DFS", "STAGEE/ST_FRIE.DFS");
	path(1, "STAGEE/ST_FRIE.DFS", "STAGEF/ST_FRIE.DFS");
	path(2, "PLAYER1E/P_FRIEA1.DFS", "PLAYER1G/P_FRIEA1.DFS");
	path(3, "PLAYER3E/P_HAM_A3.DFS", "PLAYER3I/P_HAM_A3.DFS");
	path(4, "DFS1/JOCYUS_E.DFS", "DFS1/JOCYUS_S.DFS");
	path(4, "DFS1/SELECT_E.BPE", "DFS1/SELECT_S.BPE");
	path(4, "DFS1/G_COMM_E.DFS", "DFS1/G_COMM_S.DFS");
	path(1, "DFS1/OPTION.DFS", "DFS1/OPTION.DFS");
	path(1, "DFS1/ST_SEL.BPE", "DFS1/ST_SEL.BPE");
	path(1, "PLAYER2/P_FRIEA2.DFS", "PLAYER2/P_FRIEA2.DFS");
	path(1, "SCES_013.13", "SCES_013.13");
	bust_lang_set(9);
	CHECK(bust_lang() == 0 && bust_lang_letter() == 'E', "an out-of-range language reads as English");

	/* the setting: stored, clamped, saved and loaded */
	bust_settings *const s = bust_settings_create();
	CHECK(bust_settings_language(s) == 0, "English by default");
	bust_settings_set_language(s, 3);
	CHECK(bust_settings_language(s) == 3, "set");
	bust_settings_set_language(s, 7);
	CHECK(bust_settings_language(s) == 0, "out of range reads as English");
	bust_settings_set_language(s, 2);
	char const *const file = "/tmp/test_lang_settings.txt";
	CHECK(bust_settings_save(s, file), "saved");
	bust_settings *const t = bust_settings_create();
	CHECK(bust_settings_load(t, file) && bust_settings_language(t) == 2, "loaded back");
	bust_settings_destroy(s);
	bust_settings_destroy(t);
	remove(file);

	/* the EXE's tables by language (needs the disc) */
	char const *const disc = argc > 1 ? argv[1] : NULL;
	bust_assets *const a = disc ? bust_assets_open(disc) : NULL;
	bust_exe exe;
	if (a && bust_exe_open(&exe, a)) {
		static char const *const retry[BUST_LANGS] = { "RETRY", "RE}ESSAYER", "NEUES SPIEL", "RIPROVA", "REINTENTAR" };
		static char const *const practice[BUST_LANGS] = { "PRACTICE", "EXERCICE", "TRAINING", "ALLENAMENTO", "PRA}CTICA" };
		static int const practice_x[BUST_LANGS] = { 176, 176, 176, 146, 176 };
		for (int l = 0; l < BUST_LANGS; l++) {
			bust_lang_set(l);
			bust_pause p;
			bust_pause_init(&p, &exe);
			CHECK(!strcmp(p.retry, retry[l]), "language %d: pause RETRY \"%s\"", l, p.retry);
			bust_practice_screen ps;
			bust_practice_screen_init(&ps, &exe);
			CHECK(!strcmp(ps.practice, practice[l]) && ps.practice_x == practice_x[l], "language %d: practice \"%s\" at %d", l, ps.practice, ps.practice_x);
		}
		/* the files of every language exist */
		for (int l = 1; l < BUST_LANGS; l++) {
			bust_lang_set(l);
			CHECK(bust_assets_archive(a, "STAGEE/ST_FRIE.DFS") != NULL, "language %d: the stage archive opens", l);
			CHECK(bust_assets_archive(a, "DFS1/JOCYUS_E.DFS") != NULL, "language %d: the announcer bank opens", l);
			CHECK(bust_assets_archive(a, "PLAYER1E/P_FRIEA1.DFS") != NULL, "language %d: the dancer's textures open", l);
		}
	} else {
		printf("(no disc given: the EXE tables are not checked)\n");
	}
	if (a) {
		bust_assets_close(a);
	}
	bust_lang_set(0);
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
