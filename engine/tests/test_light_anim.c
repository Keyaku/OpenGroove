/* test_light_anim.c — the stage overlays' light animation (model/light.[ch], light_anim_update and the retargets).
 *
 * No disc needed: the tables are generated from the overlays. Checks the idle state equals the stage's initial set,
 * FRIE's tier-1 retarget reaches its target after the 60-unit interval (30 frames at frame_dt 2) and is between the two
 * halfway, HEAT's matrix flicker alternates with lights 1 and 2 in antiphase, KERY's spin turns the direction at tier 2,
 * and KAPO picks its set by the song's beat counter.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/model/light.h"
#include "../src/script/content.h"
#include "../src/script/stage_script.h"
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static bust_light_retarget const *find(char const *code, bust_light_trigger const t)
{
	bust_light_retarget const *rs = NULL;
	int n = bust_content_light_retargets(code, &rs);
	for (int i = 0; i < n; i++) {
		if (rs[i].trigger == t) {
			return &rs[i];
		}
	}
	return NULL;
}

int main(int const argc, char **const argv)
{
	{
		/* the stages' lights are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	bust_light anim_out[2], ref;
	bust_light_anim a;

	printf("test: idle equals the initial set\n");
	bust_light_anim_init(&a, "FRIE");
	CHECK(a.on, "FRIE animates");
	bust_light_anim_frame(&a, 0, 0, 2, anim_out);
	bust_light_for_stage("FRIE", 0, &ref);
	CHECK(memcmp(&anim_out[0], &ref, sizeof ref) == 0, "idle FRIE light 1 differs from the initial set");

	printf("test: FRIE tier 1 retarget\n");
	bust_light_retarget const *const r = find("FRIE", BUST_LR_TIER1);
	CHECK(r != NULL, "no FRIE tier-1 retarget");
	s16 const start = ref.lcm[0][0];
	for (int f = 0; f < 15; f++) {
		bust_light_anim_frame(&a, 1, 0, 2, anim_out);
	}
	s16 const mid = anim_out[0].lcm[0][0];
	CHECK((mid > r->key[0].lcm[0] && mid < start) || (mid < r->key[0].lcm[0] && mid > start), "halfway %d not between %d and %d", mid, start, r->key[0].lcm[0]);
	for (int f = 0; f < 15; f++) {
		bust_light_anim_frame(&a, 1, 0, 2, anim_out);
	}
	CHECK(anim_out[0].lcm[0][0] == r->key[0].lcm[0] && anim_out[1].bk[0] == r->key[1].bk[0], "target not reached: %d vs %d", anim_out[0].lcm[0][0], r->key[0].lcm[0]);
	CHECK(a.int_mat[0] == 0 && a.int_col[0] == 0 && a.int_eul[0] == 0, "blends not idle after the interval");

	printf("test: HEAT flicker\n");
	printf("test: FRIE's prop-driven third set\n");
	bust_light_anim_init(&a, "FRIE");
	bust_light_anim_prop(&a, true);
	for (int f = 0; f < 31; f++) {
		bust_light_anim_frame(&a, 0, 0, 2, anim_out);
	}
	bust_light_retarget const *const p3 = find("FRIE", BUST_LR_PROP);
	CHECK(p3 != NULL, "the prop set exists");
	if (p3) {
		CHECK(memcmp(anim_out[0].lcm, p3->key[0].lcm, sizeof anim_out[0].lcm) == 0, "the prop word aims at the third set");
	}

	bust_light_anim_init(&a, "HEAT");
	bust_light_retarget const *const fa = find("HEAT", BUST_LR_FLICKER_A), *const fb = find("HEAT", BUST_LR_FLICKER_B);
	CHECK(fa && fb, "no HEAT flicker sets");
	int seen_a = 0, seen_b = 0, anti = 1;
	for (int f = 0; f < 16; f++) {
		bust_light_anim_frame(&a, 0, 0, 2, anim_out);
		if (a.int_mat[0] != 0) {
			continue;   /* look at completed blends only */
		}
		int const l1b = anim_out[0].lcm[0][2] == fb->key[0].lcm[2], l2b = anim_out[1].lcm[0][2] == fb->key[1].lcm[2];
		if (l1b) {
			seen_b++;
		} else {
			seen_a++;
		}
		if (l1b == l2b) {
			anti = 0;
		}
	}
	CHECK(seen_a > 0 && seen_b > 0, "HEAT light 1 did not alternate (A %d, B %d)", seen_a, seen_b);
	CHECK(anti, "HEAT lights 1 and 2 not in antiphase");

	printf("test: KERY spin\n");
	/* the spin is a stage script (scripts/stages/light_spin.lua with KERY's parameters), before the lights' frame */
	CHECK(stage_script_load(argc > 1 ? argv[1] : ".", "KERY", "stages.light_spin"), "KERY's light spin script");
	stage_script_do("T.self.rate, T.self.angle, T.self.nodes = 0, 0, {} return 0", 0);
	bust_light_anim_init(&a, "KERY");
	bust_stage_script_bind_lights(&a);
	stage_script_do("T.M.before_lights(T.self, { tier = 0, dt = 2 }) return 0", 0);
	bust_light_anim_frame(&a, 0, 0, 2, anim_out);
	s16 const d0 = anim_out[0].dir[0][0];
	stage_script_do("T.M.before_lights(T.self, { tier = 0, dt = 2 }) return 0", 0);
	bust_light_anim_frame(&a, 0, 0, 2, anim_out);
	CHECK(anim_out[0].dir[0][0] == d0, "KERY turns below tier 2");
	for (int f = 0; f < 200; f++) {
		stage_script_do("T.M.before_lights(T.self, { tier = 2, dt = 2 }) return 0", 0); bust_light_anim_frame(&a, 2, 0, 2, anim_out);
	}
	CHECK(stage_script_do("return T.self.rate", -1) == 200, "KERY rate %lld", (long long)stage_script_do("return T.self.rate", -1));
	CHECK(a.cur[0].e0[1] != 2224, "KERY eulers did not turn");
	bust_stage_script_bind_lights(NULL);

	printf("test: KAPO by beat\n");
	CHECK(find("KAPO", BUST_LR_TIER2_EARLY)->beat == 0xa1 && find("KAPO", BUST_LR_TIER2_LATE)->beat == 0xa1, "KAPO's beat threshold from the slti at 0x801e2f88 (got %d)", (int)find("KAPO", BUST_LR_TIER2_EARLY)->beat);
	bust_light_anim_init(&a, "KAPO");
	bust_light_anim_frame(&a, 2, 0xa0, 2, anim_out);
	CHECK(memcmp(a.tgt[0].lcm, find("KAPO", BUST_LR_TIER2_EARLY)->key[0].lcm, sizeof a.tgt[0].lcm) == 0, "KAPO early set");
	bust_light_anim_init(&a, "KAPO");
	bust_light_anim_frame(&a, 1, 0, 2, anim_out);
	CHECK(a.int_mat[0] == 0, "KAPO retargets below tier 2");
	bust_light_anim_frame(&a, 2, 0xa1, 2, anim_out);
	CHECK(memcmp(a.tgt[0].lcm, find("KAPO", BUST_LR_TIER2_LATE)->key[0].lcm, sizeof a.tgt[0].lcm) == 0, "KAPO late set");

	printf("test: HIRO is fixed\n");
	bust_light_anim_init(&a, "HIRO");
	CHECK(!a.on, "HIRO should not animate through this path");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
