/* test_custom_dancer.c — the roster past the disc's 14 (.claude/docs/engine/CONTENT.md "The roster"): a mod's data/roster.bdat adds
 * dancers that copy a base, with their own stage and rule rows by trait; a dancer whose base is missing is left out; the
 * selects list them after the disc's (no art: their names in text); a round with two of them loads and steps; their record
 * is kept by code beside the save block. The mod is written under build/ ($BUST_MODS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/app/paths.h"
#include "../src/app/slots.h"
#include "../src/game/frontend.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "../src/script/mod_files.h"
#include "../src/script/rules.h"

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
	char const *const root = "build/test_custom_dancer";
	char p[1200];
	setenv("BUST_MODS", root, 1);
	snprintf(p, sizeof p, "%s/m/mod.bdat", root);
	put(p, "[mod]\nname = \"Two more\"\nversion = 1\n");
	snprintf(p, sizeof p, "%s/m/data/roster.bdat", root);
	put(p, "[dancers: code base]\nTWIN FRIE\nSOLO HEAT\nBADX NOPE\n");
	snprintf(p, sizeof p, "%s/m/data/dancers/twin.bdat", root);
	put(p, "[dancer]\nname = \"Twin\"\nstage = KITY\nrules = STRI\n");
	bust_modfiles_reset();
	CHECK(bust_content_ensure_default(as), "the content loads with the mod's roster");
	int const twin = bust_roster_id("TWIN"), solo = bust_roster_id("SOLO");
	int const frie = bust_roster_id("FRIE"), heat = bust_roster_id("HEAT"), stri = bust_roster_id("STRI"), kity = bust_roster_id("KITY");
	CHECK(twin == BUST_ROSTER_DISC && solo == BUST_ROSTER_DISC + 1, "the custom dancers take the ids from 14 (%d, %d)", twin, solo);
	CHECK(bust_roster_id("BADX") < 0 && bust_roster_count() == BUST_ROSTER_DISC + 2, "a dancer without its base is left out (%d dancers)", bust_roster_count());
	if (failures) {
		printf("FAILURES\n"); return 1;
	}
	bust_char_def const *const t = bust_content_character_id(twin), *const f = bust_content_character_id(frie);
	CHECK(t && f && !strcmp(t->mesh[0][0], f->mesh[0][0]) && t->scale == f->scale && !strcmp(t->name, "Twin"), "TWIN is FRIE's files with its own name");
	CHECK(bust_dancer_stage(twin) == bust_dancer_stage(kity), "TWIN's stage is its trait's (KITY's)");
	CHECK(bust_dancer_stage(solo) == bust_dancer_stage(heat), "SOLO's stage is its base's");
	static bust_data d;
	CHECK(bust_rules_data(&d), "the rule tables");
	CHECK(!memcmp(d.set[twin], d.set[stri], sizeof d.set[0]) && !memcmp(&d.turn_lists[twin], &d.turn_lists[stri], sizeof(bust_match_set)),
		"TWIN uses STRI's rule rows (rules = STRI)");
	CHECK(!memcmp(d.set[solo], d.set[heat], sizeof d.set[0]) && !memcmp(d.idle_anim[solo], d.idle_anim[heat], 8), "SOLO uses its base's rule rows");
	CHECK(!strcmp(d.name[twin], "Twin") && !strcmp(d.name[solo], "SOLO") && !strcmp(d.name[stri], bust_content_character_id(stri)->name),
		"the HUD plates: TWIN's own name, SOLO's code, the disc dancers' the EXE's");
	bust_data_free(&d);

	/* the selects: the disc's orders, then the custom dancers; no disc art for them */
	CHECK(bust_fe_slot_count() == BUST_ROSTER_DISC + 2 && bust_fe_slot_dancer(14) == twin && bust_fe_slot_dancer(15) == solo, "the 1P select lists them last");
	CHECK(bust_fe_slot_art(0) == 0 && bust_fe_slot_art(13) == 13 && bust_fe_slot_art(14) == -1, "the disc's slots keep their art, the custom ones have none");
	CHECK(bust_fe_vs_cell_count() == BUST_ROSTER_DISC + 2 && bust_fe_vs_cell_dancer(15) == solo, "the versus grid has a second page");
	static bust_frontend fe;
	bust_fe_init(&fe, NULL, true);
	bust_fe_open_versus(&fe);
	CHECK(fe.v_page == 0 && fe.v_cursor[0] < 14, "the versus select opens on the first page");

	/* a round: TWIN against SOLO on TWIN's stage */
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start_free(&b, as, 7, twin, solo, 1);
	CHECK(b.stage == bust_dancer_stage(solo), "a free round is on the opponent's stage (%d)", b.stage);
	CHECK(b.rules && b.ladder.moveset[0] == twin && b.ladder.moveset[1] == solo, "the round's dancers");
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b), "the round loads");
	for (int i = 0; i < 300; i++) {
		bust_battle_tick(&b);
	}
	bust_setup_pose_dancers(&st, &b);
	bust_scene_render(&sc, r);
	CHECK(!strcmp(sc.actors[0].code, "TWIN") || !strcmp(sc.actors[0].code, "FRIE"), "actor 0 is the custom dancer (%s)", sc.actors[0].code);
	bust_setup_free(&st);

	/* the record: by code, beside the block */
	char const *const sdir = "build/test_custom_dancer/save";
	bust_slots *sl = bust_slots_create();
	if (sl && bust_slots_load(sl, sdir)) {
		bust_slots_select(sl, 0);
		bust_slot *cur = bust_slots_current(sl);
		cur->used = true;
		cur->progress.records.cleared[twin] = 1;
		cur->progress.dancer[twin].best_score = 4242;
		cur->progress.records.cleared[2] = 1;
		CHECK(bust_slots_save(sl, sdir), "the slot saves");
		bust_slots_destroy(sl);
		sl = bust_slots_create();
		CHECK(bust_slots_load(sl, sdir), "the slot loads");
		bust_slots_select(sl, 0);
		cur = bust_slots_current(sl);
		CHECK(cur && cur->progress.records.cleared[twin] == 1 && cur->progress.dancer[twin].best_score == 4242 && cur->progress.records.cleared[2] == 1
			&& cur->progress.records.cleared[solo] == 0, "the custom dancer's record round-trips by code");
	} else {
		CHECK(false, "the slots open");
	}
	bust_assets_close(as);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
