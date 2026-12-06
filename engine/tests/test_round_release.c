/* test_round_release.c — a round's archives go with it (battle_setup.c bust_setup_load_round): a run of versus rounds on every
 * stage with every dancer, through one setup, keeps no more archives open than one round needs, and each round still
 * loads, ticks and draws (its meshes and clips read from the archives it opened again). Built with -fsanitize=address it is
 * the oracle for a pointer kept past its round. */
#include <stdio.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/format/assets.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { TICKS = 300 };

static int lit(bust_renderer *const r)
{
	u32 const *const px = bust_gfx_pixels(r);
	int n = 0;
	for (int i = 0; i < 512 * 240; i++) {
		n += (px[i] & 0xffffff) != 0;
	}
	return n;
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	if (!bust_content_ensure_default(a)) {
		printf("no content; skipped\nOK\n"); bust_assets_close(a); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	static bust_battle_state b;
	static bust_battle_setup st;
	bust_scene_init(&sc);
	bust_setup_init(&st, a, r, &sc);
	int const base = bust_assets_mark(a);
	int most = 0, first_pass = 0;
	for (int pass = 0; pass < 2; pass++) {
		for (int stage = 0; stage < 12; stage++) {
			int const d0 = stage, d1 = (stage + 5 + pass) % 12;
			bust_battle_free(&b);
			bust_battle_start_versus(&b, a, 7, d0, d1, 0, pass, stage);
			CHECK(bust_setup_load_round(&st, &b), "pass %d stage %d loads", pass, stage);
			for (int t = 0; t < TICKS; t++) {
				bust_battle_set_pad(&b, 0);
				bust_battle_tick(&b);
				bust_setup_step_camera(&st, 1);
			}
			bust_setup_pose_dancers(&st, &b);
			bust_gfx_begin(r, 0);
			bust_scene_render(&sc, r);
			bust_gfx_end(r);
			int const open = bust_assets_mark(a) - base, n = lit(r);
			if (open > most) {
				most = open;
			}
			if (pass == 0 && stage == 0) {
				first_pass = open;
			}
			CHECK(n > 512 * 240 / 4, "pass %d stage %d draws (%d lit pixels)", pass, stage, n);
		}
	}
	printf("  archives open past the start: %d after the first round, at most %d over 24 rounds\n", first_pass, most);
	CHECK(most <= 8, "a round's archives are released when the next loads (%d open at most)", most);
	bust_setup_free(&st);
	CHECK(bust_assets_mark(a) == base, "none left after the setup (%d)", bust_assets_mark(a) - base);
	{
		/* a kept archive survives a release (bust_archive_keep), and goes with the next release once given back */
		int const m = bust_assets_mark(a);
		bust_archive *const k = bust_assets_archive(a, "DFS1/G_COMM_E.DFS");
		bust_archive const *const other = bust_assets_archive(a, "DFS1/MODESEL.DFS");
		CHECK(k && other && bust_assets_mark(a) == m + 2, "two archives open");
		bust_archive_keep(k);
		bust_assets_release_since(a, m);
		CHECK(bust_assets_mark(a) == m + 1 && bust_assets_archive(a, "DFS1/G_COMM_E.DFS") == k && bust_archive_count(k) > 0,
			"the kept one stays open and cached, the other is closed (%d left)", bust_assets_mark(a) - m);
		bust_archive_unkeep(k);
		bust_assets_release_since(a, m);
		CHECK(bust_assets_mark(a) == m, "given back, the next release closes it");
	}
	bust_battle_free(&b);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
