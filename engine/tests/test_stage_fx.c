/* test_stage_fx.c — the stage background colour (data/stages clear_fade: FRIE's three-colour ramp from its overlay's
 * colours; clear_tier: KAPO's grey; the rest black). */
#include <stdio.h>

#include "../src/format/assets.h"
#include "../src/game/stage_fx.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	CHECK(bust_stage_tier(14999) == 0 && bust_stage_tier(15000) == 1 && bust_stage_tier(44999) == 1 && bust_stage_tier(45000) == 2, "tiers");
	bust_stage_fx fx;
	bust_stage_fx_init(&fx);
	CHECK(bust_stage_fx_clear(&fx, 2, 0) == 0x568cfb, "FRIE starts sky blue (%06x)", bust_stage_fx_clear(&fx, 2, 0));
	for (int i = 0; i < 100; i++) {
		bust_stage_fx_tick(&fx, 2, 0);
	}
	CHECK(fx.progress == 0, "tier 0 does not ramp");
	for (int i = 0; i < 1000; i++) {
		bust_stage_fx_tick(&fx, 2, 1);
	}
	CHECK(fx.progress == 0x1000, "tier 1 caps at 0x1000 (%x)", fx.progress);
	CHECK(bust_stage_fx_clear(&fx, 2, 1) == 0x93968d, "at 0x1000 the colour is the second (%06x)", bust_stage_fx_clear(&fx, 2, 1));
	for (int i = 0; i < 1000; i++) {
		bust_stage_fx_tick(&fx, 2, 2);
	}
	CHECK(fx.progress == 0x2000 && bust_stage_fx_clear(&fx, 2, 2) == 0x585857, "tier 2 ends on the third colour (%06x)", bust_stage_fx_clear(&fx, 2, 2));
	bust_stage_fx_init(&fx);
	CHECK(bust_stage_fx_clear(&fx, 10, 2) == 0xc0c0c0 && bust_stage_fx_clear(&fx, 10, 1) == 0, "KAPO is grey at tier 2 only");
	CHECK(bust_stage_fx_clear(&fx, 5, 2) == 0, "other stages stay black");
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
