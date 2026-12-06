/* test_pink_replay.c — PINK's ship (scripts/stages/ship.lua with PINK's parameters) against a per-frame capture of the real
 * game.
 *
 * tools/trace/battle_dump.lua on stage 6, player 1's score held across tiers 1, 2, 1, 2, with
 * BD_REGIONS="0x801e3e00:0x60,smat+0:20" writes per battle frame the ship's words (t 0x801e3e08, phase 0c, rot 20, speed 22,
 * shake 24, beam 26, scale 3c, state 48, seen2 4c) and root 0's slot matrix. For every frame whose words changed the test
 * runs one step of the script from the previous frame's and compares them, and checks the slot matrix's rotation against
 * R_y(rot) x scale.
 *
 * Capture: proprietary/re/pink/dump.bin (or BUST_PINK_CAPTURE); game data, skipped without it.
 */
#include <math.h>

#include "../src/util/math.h"
#include "stage_script_util.h"
#include "testutil.h"

enum { BLK = 16 + 0x60 + 0x20 };
#define W(m, a) ((m) + 16 + ((a) - 0x801e3e00u))

/* The ship's words of a block as Lua: assignments to s (load) or a comparison with s (same). */
static void words(u8 const *const m, char *const out, size_t const size, bool const compare)
{
	char const *const op = compare ? "==" : "=", *const sep = compare ? " and " : "; ";
	snprintf(out, size, "%ss.t %s %d%ss.phase %s %d%ss.rot %s %d%ss.speed %s %u%ss.shake %s %d%ss.beam %s %u%ss.scale %s %d%ss.state %s %d%ss.seen2 %s %s",
		compare ? "return " : "", op, (s32)rd32(W(m, 0x801e3e08u)), sep, op, (s32)rd32(W(m, 0x801e3e0cu)), sep, op, (s16)rd16(W(m, 0x801e3e20u)), sep,
		op, rd16(W(m, 0x801e3e22u)), sep, op, (s16)rd16(W(m, 0x801e3e24u)), sep, op, *W(m, 0x801e3e26u), sep, op, (s32)rd32(W(m, 0x801e3e3cu)),
		sep, op, (int)(s32)rd32(W(m, 0x801e3e48u)), sep, op, *W(m, 0x801e3e4cu) ? "true" : "false");
}

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "PINK", "stages.ship")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	char const *const env = getenv("BUST_PINK_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/pink/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, mats = 0, mat_ok = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		s32 const wstate = (s32)rd32(W(m1, 0x801e3e48u)), wrot = (s16)rd16(W(m1, 0x801e3e20u)), wscale = (s32)rd32(W(m1, 0x801e3e3cu));
		if (wstate) {
			u8 const *const mx = m1 + 16 + 0x60;
			s32 const c = bust_cos(wrot), sn = bust_sin(wrot);
			mats++;
			if (abs((s16)rd16(mx) - (c * wscale >> 12)) <= 1 && abs((s16)rd16(mx + 4) - (sn * wscale >> 12)) <= 1 && abs((s16)rd16(mx + 8) - wscale) <= 1) {
				mat_ok++;
			}
		}
		if (!memcmp(m0 + 16, m1 + 16, 0x60)) {
			continue;
		}
		if (rd32(W(m0, 0x801e3e3cu)) == 0) {
			continue;   /* the overlay's setup (scale 0x1000, speed 0x1000) has not run */
		}
		char src[1200], w0[500], w1[500];
		words(m0, w0, sizeof w0, false);
		words(m1, w1, sizeof w1, true);
		snprintf(src, sizeof src, "T.M.init(T.self, {}) local s = T.self; %s; T.M.step(s, %d, %d, 0) %s", w0, (int)rd32(m1 + 8), (int)(s32)rd32(m1 + 12), w1);
		steps++;
		if (stage_script_do(src, 0)) {
			ok++;
		} else if (steps - ok <= 8) {
			printf("  frame %u differs\n", rd32(m0));
		}
	}
	printf("ship: %d of %d changed frames step; the slot matrix's rotation and scale: %d of %d\n", ok, steps, mat_ok, mats);
	blob_free(&d);
	if (ok != steps || mat_ok != mats) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
