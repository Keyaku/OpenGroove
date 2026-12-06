/* test_mod_files.c — the mods (script/mod_files.h): of two enabled mods with the same file the later-loading one's wins
 * whole, a disabled mod is skipped, a mod's stage file replaces the engine's layer (a trait read through the layers), and a
 * mod's Lua module is found before the engine's, a mod's texture replaces an archive entry (a broken one is not used). The mods are written under build/ ($BUST_MODS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"

#include "../src/app/paths.h"
#include "../src/pack/texture_png.h"
#include "../src/script/content.h"
#include "../src/script/menu.h"
#include "../src/script/mod_files.h"
#include "../src/script/script.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void put_bytes(char const *const path, u8 const *const d, size_t const n)
{
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", path);
	char *const slash = strrchr(dir, '/');
	if (slash) {
		*slash = 0; bust_make_dirs(dir);
	}
	FILE *const f = fopen(path, "wb");
	if (f) {
		fwrite(d, 1, n, f); fclose(f);
	}
}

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
	char const *const root = "build/test_mods";
	char p[1200];
	setenv("BUST_MODS", root, 1);
	snprintf(p, sizeof p, "%s/a/mod.bdat", root);
	put(p, "[mod]\nname = \"Mod A\"\nversion = 1\n");
	snprintf(p, sizeof p, "%s/a/data/menus/extra.bdat", root);
	put(p, "[menu]\ntitle = A\n\n[row]\nlabel = FROM_A\naction = practice\n");
	snprintf(p, sizeof p, "%s/a/data/stages/stri.bdat", root);
	put(p, "[stage]\nshadows = none\nfloor_sort = 0x40\n");
	snprintf(p, sizeof p, "%s/a/mod_probe.lua", root);
	put(p, "return 42\n");
	snprintf(p, sizeof p, "%s/b/mod.bdat", root);
	put(p, "[mod]\nname = \"Mod B\"\norder = 5\n");
	snprintf(p, sizeof p, "%s/b/data/menus/extra.bdat", root);
	put(p, "[menu]\ntitle = B\n\n[row]\nlabel = FROM_B\naction = practice\n");
	snprintf(p, sizeof p, "%s/c/mod.bdat", root);
	put(p, "[mod]\nname = \"Mod C\"\norder = 9\nenabled = false\n");
	snprintf(p, sizeof p, "%s/c/data/menus/extra.bdat", root);
	put(p, "[menu]\ntitle = C\n");

	bust_modfiles_reset();
	CHECK(bust_modfiles_count() == 2, "two enabled mods (%d)", bust_modfiles_count());
	CHECK(bust_modfiles_count() == 2 && !strcmp(bust_modfiles_name(0), "Mod B"), "B (order 5) wins over A");
	bust_content_set_engine_scripts("scripts");
	char path[1200];
	bust_engine_file("data/menus/extra.bdat", path, sizeof path);
	CHECK(strstr(path, "/b/") != NULL, "extra.bdat from B (%s)", path);
	bust_engine_file("data/menus/main.bdat", path, sizeof path);
	CHECK(!strcmp(path, "scripts/data/menus/main.bdat"), "main.bdat from the engine (%s)", path);
	bust_fe_menu_ctx const ctx = { false, false };
	bust_fe_row rows[8];
	char title[32];
	int const n = bust_script_menu_rows(NULL, "extra", &ctx, rows, 8, title);
	CHECK(n == 1 && !strcmp(title, "B") && !strcmp(rows[0].label, "FROM_B"), "the EXTRA list is B's whole (%d rows, %s; no BACK row: the bar's)", n, title);

	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (a) {
		/* a texture: G_COMM_E's entry 1 with its index plane changed, as mod A's PNGs; entry 3 a broken file */
		bust_archive *const ar = bust_assets_archive(a, "DFS1/G_COMM_E.DFS");
		bust_texture t, t2, got;
		bool const have = ar && bust_archive_texture(ar, 1, &t) && !t.direct && bust_archive_texture(ar, 3, &t2);
		CHECK(have, "G_COMM_E's textures 1 and 3");
		if (have) {
			for (u32 k = 0; k < t.w * t.h; k++) {
				t.index[k] = (u8)(k % 7);
			}
			bust_texture_pngs pn;
			CHECK(bust_texture_encode(&t, &pn), "encode the replacement");
			snprintf(p, sizeof p, "%s/a/textures/DFS1/G_COMM_E.DFS/001.png", root);
			put_bytes(p, pn.main_png, pn.main_len);
			snprintf(p, sizeof p, "%s/a/textures/DFS1/G_COMM_E.DFS/001.pal.png", root);
			put_bytes(p, pn.pal_png, pn.pal_len);
			bust_free(pn.main_png);
			bust_free(pn.pal_png);
			snprintf(p, sizeof p, "%s/a/textures/DFS1/G_COMM_E.DFS/003.png", root);
			put_bytes(p, (u8 const *)"not a png", 9);
			bust_modfiles_reset();
			bust_modfiles_install();
			bool const same = bust_archive_texture(ar, 1, &got) && got.w == t.w && got.h == t.h && !memcmp(got.index, t.index, (size_t)t.w * t.h);
			CHECK(same, "entry 1 is mod A's");
			bust_texture_free(&got);
			CHECK(bust_archive_texture(ar, 3, &got) && got.w == t2.w && got.h == t2.h, "a broken replacement keeps the original");
			bust_texture_free(&got);
			bust_texture_free(&t);
			bust_texture_free(&t2);
			bust_assets_set_texture_hook(NULL);
		}
	}
	if (a && bust_content_ensure_default(a)) {
		bust_stage_def const *const d = bust_content_stage(1);
		CHECK(d && d->floor_sort == 0x40, "STRI's floor_sort from mod A's layer (%d)", d ? d->floor_sort : -2);
		bust_script *const s = bust_content_runtime();
		lua_State *const L = bust_script_state(s);
		CHECK(bust_script_require(s, "mod_probe") && lua_tointeger(L, -1) == 42, "mod A's Lua module");
		lua_settop(L, 0);
	} else {
		printf("  no disc: the content part skipped\n");
	}
	if (a) {
		bust_assets_close(a);
	}
	unsetenv("BUST_MODS");
	bust_modfiles_reset();
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
