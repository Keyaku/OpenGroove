/* test_stage_depth.c — a stage's faces sorted farther than the dancers' (data/stages stage_depth): ROBO's stage draw
 * (0x80037d04..0x80037d2c) moves the ordering-table head 0x90 bytes up around the stage's nodes on stage type 11, so its
 * faces sort 0x24 buckets farther. The capture `robo_roof` (frame 1000) has every stage face 0x3c buckets nearer than its
 * corners' bucket and the dancers' 0x60: the engine's buckets with the shift sit at the dancers' offset. Here: the content's
 * value, and a ROBO frame drawn with and without it, the stage's sort keys moved by the shift and the dancers' not. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/format/assets.h"
#include "../src/gfx/gfx.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { MAXP = 8192 };
typedef struct { int n, tag[MAXP], key[MAXP]; } dump;

/* the polygons' dump tags and sort keys (gfx.c: "P ... depth culled tag f0 f1 f2 c0 c1 c2 c3 key") */
static void render(bust_scene *const sc, bust_renderer *const r, dump *const d)
{
	FILE *const f = tmpfile();
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_poly_dump = f;
	bust_scene_render(sc, r);
	bust_gfx_poly_dump = NULL;
	bust_gfx_end(r);
	rewind(f);
	char line[4096];
	d->n = 0;
	while (fgets(line, sizeof line, f) && d->n < MAXP) {
		if (line[0] != 'P') {
			continue;
		}
		char *t[96];
		int nt = 0;
		char *rest = NULL;
		for (char *s = strtok_r(line, " \n", &rest); s; s = strtok_r(NULL, " \n", &rest)) {
			if (nt >= 96) {
				break;
			}
			t[nt++] = s;
		}
		if (nt < 12) {
			continue;
		}
		d->tag[d->n] = atoi(t[nt - 9]);
		d->key[d->n] = atoi(t[nt - 1]);
		d->n++;
	}
	fclose(f);
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_content const *const c = bust_content_get();
	int robo = -1, others = 0;
	for (int i = 0; i < c->stage_count; i++) {
		if (!strcmp(bust_content_stage_def(c, i)->code, "ROBO")) {
			robo = i;
		} else {
			others += bust_content_stage_def(c, i)->stage_depth != 0;
		}
	}
	CHECK(robo >= 0 && bust_content_stage_def(c, robo)->stage_depth == 0x24 && others == 0, "ROBO's stage faces sort 0x24 buckets farther, no other stage's");

	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	static bust_battle_state b;
	static bust_battle_setup st;
	static dump with, without;
	bust_scene_init(&sc);
	bust_setup_init(&st, a, r, &sc);
	bust_battle_start(&b, a, 7, 0, 1, robo);
	CHECK(bust_setup_load_round(&st, &b), "ROBO's round loads");
	CHECK(sc.stage_depth_shift == 0x24, "the scene takes the stage's shift (%d)", sc.stage_depth_shift);
	render(&sc, r, &with);
	sc.stage_depth_shift = 0;
	render(&sc, r, &without);
	int stage = 0, moved = 0, dancers = 0, kept = 0;
	CHECK(with.n == without.n && with.n > 0, "the same polygons (%d, %d)", with.n, without.n);
	for (int i = 0; i < with.n && i < without.n; i++) {
		if (with.key[i] < 0 || without.key[i] < 0) {
			continue;
		}
		int const d = with.key[i] - without.key[i];
		if (with.tag[i] >= 0 && with.tag[i] < 100) {
			stage++; moved += d >= 35 && d <= 36;
		}   /* key = bucket x 4092 / 4096 */
		else {
			dancers++; kept += d == 0;
		}
	}
	printf("  stage faces %d (%d moved by the shift), other faces %d (%d unmoved)\n", stage, moved, dancers, kept);
	CHECK(stage > 100 && moved == stage, "every stage face's sort key moves by the shift");
	CHECK(dancers > 0 && kept == dancers, "no other face's moves");
	bust_setup_free(&st);
	bust_battle_free(&b);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
