/* test_script_camera.c — a stage script drives the camera (.claude/docs/engine/CONTENT.md "Cameras"): bust.stage.set_camera holds a
 * placement over the director's and the path's, bust.stage.camera reads the placement, and set_camera() with no argument
 * gives the camera back. The script and its stage layer are a mod written under build/ ($BUST_MODS). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/app/paths.h"
#include "../src/app/stage_behaviours.h"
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
	bust_assets *const as = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!as) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	char const *const root = "build/test_script_camera";
	char p[1200];
	setenv("BUST_MODS", root, 1);
	snprintf(p, sizeof p, "%s/m/mod.bdat", root);
	put(p, "[mod]\nname = \"Camera hold\"\n");
	snprintf(p, sizeof p, "%s/m/data/stages/frie.bdat", root);
	put(p, "[behaviour]\nscript = stages.cam_hold\nfrom = 10\nto = 40\n");
	snprintf(p, sizeof p, "%s/m/stages/cam_hold.lua", root);
	put(p,
		"local M = {}\n"
		"function M.init(self) self.n = 0 end\n"
		"function M.tick(self, ctx)\n"
		"\tself.n = self.n + 1\n"
		"\tif self.n == self.params.from then local ex, ey, ez = bust.stage.camera() SEEN = { ex, ey, ez } end\n"
		"\tif self.n >= self.params.from and self.n < self.params.to then bust.stage.set_camera(1000, -500, -3000 - self.n, 0, -200, 0, 0.25)\n"
		"\telseif self.n == self.params.to then bust.stage.set_camera() end\n"
		"end\n"
		"return M\n");
	bust_modfiles_reset();
	if (!bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 2, 1, 2);   /* FRIE's stage */
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b), "the round loads");
	bust_stage_behaviours_init(&st, &b);
	vec3 before = { 0 }, held = { 0 }, after = { 0 };
	bool held_on = false, released = false;
	for (int i = 1; i <= 60; i++) {
		bust_battle_tick(&b);
		bust_stage_behaviours_tick(&st, &b, r, 0);
		bust_setup_step_camera(&st, 1);
		if (i == 9) {
			before = st.placement.eye;
		}
		if (i == 20) {
			held = st.placement.eye; held_on = st.script_cam_on; CHECK(fabsf(st.placement.roll - 0.25f) < 1e-6f && st.placement.target.y == -200.0f, "the held target and roll");
		}
		if (i == 50) {
			after = st.placement.eye; released = !st.script_cam_on;
		}
	}
	CHECK(held_on && held.x == 1000.0f && held.y == -500.0f && held.z == -3020.0f, "the script holds the camera (eye %.0f %.0f %.0f)", held.x, held.y, held.z);
	CHECK(before.x != 1000.0f || before.y != -500.0f, "before the hold the camera is the round's own");
	CHECK(released && (after.x != 1000.0f || after.y != -500.0f), "set_camera() gives the camera back (eye %.0f %.0f %.0f)", after.x, after.y, after.z);
	bust_setup_free(&st);
	bust_assets_close(as);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
