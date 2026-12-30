/* test_light_sets.c — a stage's second light set ([lights_alt]): ROBO's setup (0x801e58e8..0x801e5980) takes it when
 * dancer slot 0 is the CPU (CharStruct + 5), the first with lights 1 and 2 swapped; no other stage has one. The round
 * takes the set by slot 0's flag. */
#include <stdio.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/format/assets.h"
#include "../src/model/light.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bool same_light(bust_light_def const *const a, bust_light_def const *const b) { return !memcmp(a, b, sizeof *a); }
static bool same(bust_light const *const a, bust_light const *const b) { return !memcmp(a, b, sizeof *a); }

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	static bust_battle_state b;
	static bust_battle_setup st;
	bust_scene_init(&sc);
	bust_setup_init(&st, a, r, &sc);
	bust_content const *const c = bust_content_get();
	CHECK(c->loaded, "the content loads");

	int robo = -1, others = 0;
	for (int i = 0; i < c->stage_count; i++) {
		bust_stage_def const *const d = bust_content_stage_def(c, i);
		if (!strcmp(d->code, "ROBO")) {
			robo = i; continue;
		}
		others += d->lights_alt.present;
	}
	CHECK(robo >= 0 && others == 0, "ROBO is a stage (%d) and no other stage has a second set (%d do)", robo, others);
	if (robo >= 0) {
		bust_stage_def const *const d = bust_content_stage_def(c, robo);
		CHECK(d->lights.present && d->lights_alt.present, "ROBO has both sets");
		CHECK(same_light(&d->lights_alt.light[0], &d->lights.light[1]) && same_light(&d->lights_alt.light[1], &d->lights.light[0])
			&& same_light(&d->lights_alt.light[2], &d->lights.light[2]), "the second set is the first with lights 1 and 2 swapped");

		/* the round: the human on port 1 (slot 0 the CPU) takes the second set, on port 0 the first */
		for (int cpu0 = 0; cpu0 < 2; cpu0++) {
			bust_battle_free(&b);
			bust_battle_start(&b, a, 7, 0, 1, robo);
			b.human = b.ctx.active_player = cpu0;
			if (!bust_setup_load_round(&st, &b)) {
				CHECK(false, "ROBO's round loads"); continue;
			}
			CHECK(b.dancer[0].flag5 == (cpu0 != 0), "slot 0's CPU flag follows the human's port (%d)", b.dancer[0].flag5);
			bust_light want0, want1;
			bust_light_for_stage_alt("ROBO", cpu0 != 0, 0, &want0);
			bust_light_for_stage_alt("ROBO", cpu0 != 0, 1, &want1);
			CHECK(sc.light_on && same(&sc.light[0], &want0) && same(&sc.light[1], &want1), "slot 0 %s: the round's dancer lights are the %s set",
				cpu0 ? "the CPU" : "human", cpu0 ? "second" : "first");
		}
		bust_light first1, alt0;
		bust_light_for_stage_alt("ROBO", false, 1, &first1);
		bust_light_for_stage_alt("ROBO", true, 0, &alt0);
		CHECK(same(&first1, &alt0), "the second set's light 1 is the first set's light 2");
	}
	bust_setup_free(&st);
	bust_battle_free(&b);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
