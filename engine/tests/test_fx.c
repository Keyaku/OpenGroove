/* test_fx.c — the spark-burst effects (kinds 6, 7, 8) run their stages and end. */
#include <stdio.h>
#include <string.h>

#include "../src/game/fx.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void run_kind(int const kind, int *const frames_out, int *const max_sprites, bool *const glow)
{
	bust_rng rng;
	bust_rng_seed(&rng, 1234);
	bust_fx fx;
	s32 const root[3] = { -855, 765, 295 };
	bust_fx_start(&fx, kind, root, BUST_FX_INTENSITY, 0, false, &rng);
	CHECK(bust_fx_active(&fx), "kind %d starts", kind);
	bust_fx_sprite sp[BUST_FX_SPRITES];
	int frames = 0, mx = 0;
	*glow = false;
	while (bust_fx_active(&fx) && frames < 2000) {
		int const n = bust_fx_frame(&fx, 2, &rng, sp);
		if (n > mx) {
			mx = n;
		}
		for (int i = 0; i < n; i++) {
			/* the palette (bust_fx_sprite.pal): the orbit, the rising puffs and the flash read the effect table's entry 1
			 * (0x8001ae0c, 0x8001a67c, 0x8001b128: +0x44), the bursts entry 3 (0x8001bcf8: +0xa4) */
			CHECK(sp[i].pal == (kind <= 3), "kind %d sprite %d: palette %d", kind, i, sp[i].pal);
			if (kind == 1) {
				CHECK(sp[i].clut_row == 6 || sp[i].clut_row == 13 || (sp[i].clut_row >= 8 && sp[i].clut_row <= 11), "the orbit's row %d", sp[i].clut_row);
			}
			CHECK((sp[i].z == 295 || kind == 1 || kind == 2) && sp[i].bright >= 0 && sp[i].bright <= 0xff && sp[i].scale >= -4000, "sprite %d in range (%d %d)", i, sp[i].bright, sp[i].scale);
			if (sp[i].x == root[0] && sp[i].y == root[1]) {
				*glow = true;
			}
		}
		frames++;
	}
	*frames_out = frames;
	*max_sprites = mx;
}

int main(void)
{
	int frames, mx;
	bool glow;
	run_kind(4, &frames, &mx, &glow);
	CHECK(frames > 10 && frames < 200 && mx == 0, "kind 4 (the ring alone): %d frames", frames);
	run_kind(5, &frames, &mx, &glow);
	CHECK(frames > 20 && frames < 500 && mx >= 3, "kind 5: %d frames, up to %d sparks", frames, mx);
	run_kind(6, &frames, &mx, &glow);
	CHECK(!bust_fx_active(&(bust_fx){ 0 }), "an empty effect is inactive");
	CHECK(frames > 20 && frames < 300 && mx >= 3 && mx <= 4, "kind 6: %d frames, up to %d sparks", frames, mx);
	run_kind(7, &frames, &mx, &glow);
	CHECK(frames > 40 && frames < 600 && mx >= 7 && mx <= 9, "kind 7: %d frames, up to %d sparks", frames, mx);
	run_kind(8, &frames, &mx, &glow);
	CHECK(frames > 60 && frames < 800 && mx >= 7 && mx <= 9, "kind 8: %d frames, up to %d sprites", frames, mx);
	CHECK(glow, "kind 8 shows the centre glow");

	run_kind(1, &frames, &mx, &glow);
	CHECK(frames > 50 && frames < 600 && mx >= 8, "kind 1: %d frames, up to %d sprites", frames, mx);
	run_kind(2, &frames, &mx, &glow);
	CHECK(frames > 40 && frames < 400 && mx >= 4, "kind 2: %d frames, up to %d sprites", frames, mx);
	run_kind(3, &frames, &mx, &glow);
	CHECK(frames >= 8 && frames <= 20 && mx == 1, "kind 3: %d frames, %d sprite", frames, mx);

	{
		bust_rng r2;
		bust_rng_seed(&r2, 5);
		bust_fx fx7;
		s32 const rt[3] = { 10, 20, 30 };
		bust_fx_ring ring;
		bust_fx_start(&fx7, 8, rt, BUST_FX_INTENSITY, 0, false, &r2);
		bust_fx_sprite spr[BUST_FX_SPRITES];
		for (int i = 0; i < 20; i++) {
			bust_fx_frame(&fx7, 2, &r2, spr);
		}
		CHECK(bust_fx_ring_get(&fx7, &ring) && ring.radius == BUST_FX_INTENSITY * 600 && ring.x == 10 && ring.g > 0, "kind 8's ring: radius %d, green %d", ring.radius, ring.g);
		bust_fx_start(&fx7, 6, rt, BUST_FX_INTENSITY, 0, false, &r2);
		CHECK(bust_fx_ring_get(&fx7, &ring) && ring.radius == BUST_FX_INTENSITY * 500, "kind 6's ring radius %d", ring.radius);
		bust_fx_start(&fx7, 2, rt, BUST_FX_INTENSITY, 0, false, &r2);
		CHECK(!bust_fx_ring_get(&fx7, &ring), "kind 2 has no ring");
	}

	/* kinds that are not ported do nothing, and a stopped effect is silent */
	bust_rng rng;
	bust_rng_seed(&rng, 1);
	bust_fx fx;
	s32 const root[3] = { 0, 0, 0 };
	bust_fx_start(&fx, 9, root, BUST_FX_INTENSITY, 0, false, &rng);
	CHECK(!bust_fx_active(&fx), "kind 9 does not exist");
	bust_fx_start(&fx, 7, root, BUST_FX_INTENSITY, 0, false, &rng);
	bust_fx_stop(&fx);
	bust_fx_sprite sp[BUST_FX_SPRITES];
	CHECK(bust_fx_frame(&fx, 2, &rng, sp) == 0, "a stopped effect draws nothing");
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
