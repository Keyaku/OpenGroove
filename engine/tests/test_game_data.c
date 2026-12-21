/* test_game_data.c — SYSTEM's GAME DATA row and its page through the real game loop (scripts/auto/game_data.lua),
 * given a disc tree: the disc's quick pack and synthetic packs of another edition in a packs' folder, the game started on
 * the first; the page lists them with the played one marked; a folder without a pack is chosen and not kept, one with
 * packs is kept (its copy of an imported pack left out) and then forgotten; another pack is chosen behind its question,
 * and the run ends where the game would start again, that pack remembered as the disc. The quick pack is also the one this engine's
 * version makes of a disc it knows: ORIGINAL by its fingerprint (app/known_packs.inc), for the three editions' trees. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <unistd.h>

#include "../src/app/disc_pack.h"
#include "../src/app/packs.h"
#include "../src/game/region.h"
#include "../src/pack/pack.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	int region = BUST_REGION_COUNT;
	struct stat st;
	for (int r = 0; argc > 1 && r < BUST_REGION_COUNT; r++) {
		char exe[1200];
		snprintf(exe, sizeof exe, "%s/%s", argv[1], bust_region_exe_name((bust_region)r));
		if (stat(exe, &st) == 0) {
			region = r;
		}
	}
	if (region == BUST_REGION_COUNT) {
		printf("test_game_data: no disc tree given: skipped\nOK\n");
		return 0;
	}
	printf("test: GAME DATA through the game\n");
	char dir[256], cmd[4096], played[1200], other[1200], path[1200];
	snprintf(dir, sizeof dir, "/tmp/bust_test_game_data_%d", (int)getpid());
	snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s/packs %s/config %s/data", dir, dir, dir, dir);
	CHECK(system(cmd) == 0, "the scratch directories");
	snprintf(played, sizeof played, "%s/packs/%s.bustpak", dir, bust_region_exe_name((bust_region)region));
	CHECK(bust_disc_pack(argv[1], played, BUST_DISC_PACK_QUICK, NULL, NULL) == 0, "the disc's quick pack is made");
	bust_pack_info info;
	CHECK(bust_pack_info_read(played, &info) && info.region == region && info.current, "it is this edition's, of this version");
	CHECK(info.origin == BUST_PACK_ORIGINAL, "and a pack the engine knows: ORIGINAL (fingerprint 0x%08x; `bustpack info` prints the row for app/known_packs.inc)",
		(unsigned)info.fingerprint);

	/* another edition's pack, of nothing but its boot file's name and a content version: listed, never loaded */
	int const second = region == BUST_REGION_PAL ? BUST_REGION_NTSC_U : BUST_REGION_PAL;
	snprintf(other, sizeof other, "%s/packs/%s.bustpak", dir, bust_region_exe_name((bust_region)second));
	bust_pack_writer *const w = bust_pack_writer_create(other);
	char name[64], v[64];
	snprintf(name, sizeof name, "file/%s", bust_region_exe_name((bust_region)second));
	int const vn = snprintf(v, sizeof v, "[content]\nversion = %d\n", bust_content_version());
	CHECK(w && bust_pack_writer_add(w, name, BUST_PACK_DATA, (u8 const *)"", 0, false)
		&& bust_pack_writer_add(w, "content/version.bdat", BUST_PACK_DATA, (u8 const *)v, (size_t)vn, true) && bust_pack_writer_finish(w), "a second edition's pack");
	/* a copy of it in a folder to choose, beside a pack no other folder has; and an empty folder */
	snprintf(cmd, sizeof cmd, "mkdir -p '%s/empty' '%s/kept' && cp '%s' '%s/kept/copy.bustpak'", dir, dir, other, dir);
	CHECK(system(cmd) == 0, "a folder with a copy of the second pack, and an empty one");
	int const third = region == BUST_REGION_JA ? BUST_REGION_NTSC_U : BUST_REGION_JA;
	snprintf(path, sizeof path, "%s/kept/third.bustpak", dir);
	bust_pack_writer *const w3 = bust_pack_writer_create(path);
	snprintf(name, sizeof name, "file/%s", bust_region_exe_name((bust_region)third));
	CHECK(w3 && bust_pack_writer_add(w3, name, BUST_PACK_DATA, (u8 const *)"", 0, false)
		&& bust_pack_writer_add(w3, "content/version.bdat", BUST_PACK_DATA, (u8 const *)v, (size_t)vn, true) && bust_pack_writer_finish(w3), "a third edition's pack in it");
	/* and in the packs' folder another pack of the second edition (one more entry): two rows of one label, the cursor has
	 * to tell them apart; the script chooses the last */
	snprintf(other, sizeof other, "%s/packs/zz_more.bustpak", dir);
	bust_pack_writer *const w2 = bust_pack_writer_create(other);
	snprintf(name, sizeof name, "file/%s", bust_region_exe_name((bust_region)second));
	CHECK(w2 && bust_pack_writer_add(w2, name, BUST_PACK_DATA, (u8 const *)"", 0, false) && bust_pack_writer_add(w2, "file/EXTRA", BUST_PACK_DATA, (u8 const *)"x", 1, false)
		&& bust_pack_writer_add(w2, "content/version.bdat", BUST_PACK_DATA, (u8 const *)v, (size_t)vn, true) && bust_pack_writer_finish(w2), "another pack of the second edition");

	snprintf(cmd, sizeof cmd, "SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_CONFIG_HOME='%s/config' XDG_DATA_HOME='%s/data' BUST_PACKS_DIR='%s/packs' "
		"BUST_PICK_FOLDER='%s/empty:%s/kept' timeout 240 ./build/bust_a_groove --pack '%s' --auto scripts/auto/game_data.lua > '%s/out.txt' 2>&1", dir, dir, dir, dir, dir,
		played, dir);
	int const rc = system(cmd);
	static char out[1 << 18];
	snprintf(path, sizeof path, "%s/out.txt", dir);
	FILE *f = fopen(path, "r");
	size_t const n = f ? fread(out, 1, sizeof out - 1, f) : 0;
	if (f) {
		fclose(f);
	}
	out[n] = 0;
	for (char const *l = out; l && *l;) {
		char const *const e = strchr(l, '\n');
		if (!strncmp(l, "auto:", 5) || !strncmp(l, "FAIL", 4) || !strncmp(l, "game data:", 10)) {
			printf("  %.*s\n", e ? (int)(e - l) : (int)strlen(l), l);
		}
		l = e ? e + 1 : NULL;
	}
	CHECK(rc == 0, "the run passes its own checks (exit %d)", rc);
	char want[1400];
	snprintf(want, sizeof want, "game data: starting again on %s\n", other);
	CHECK(strstr(out, want) != NULL, "the run ends where the game starts again on the other pack");
	CHECK(strstr(out, "game data: no pack in the chosen folder") != NULL && strstr(out, "notice: NO PACK IN THAT FOLDER") != NULL,
		"the folder without a pack was refused, and the player told");
	snprintf(path, sizeof path, "%s/data/bust_a_groove/packs_folder", dir);
	CHECK(stat(path, &st) != 0, "no folder is kept at the end: the empty one refused, the other forgotten");
	char last[1300] = "";
	snprintf(path, sizeof path, "%s/data/bust_a_groove/last_disc", dir);
	f = fopen(path, "r");
	if (f) {
		if (!fgets(last, sizeof last, f)) {
			last[0] = 0;
		}
		fclose(f);
	}
	last[strcspn(last, "\r\n")] = 0;
	CHECK(!strcmp(last, other), "the other pack is remembered as the disc (%s)", last);
	snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
	CHECK(system(cmd) == 0, "the scratch directories removed");
	if (failures) {
		printf("test_game_data: %d FAILED\n", failures); return 1;
	}
	printf("test_game_data: OK\n");
	return 0;
}
