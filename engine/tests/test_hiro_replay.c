/* test_hiro_replay.c — HIRO's disco floor and the light it casts (scripts/stages/pattern_floor.lua with HIRO's parameters)
 * against a per-frame capture.
 *
 * tools/trace/battle_dump.lua on stage 8 with player 1's score held across the tiers and
 *   BD_REGIONS="0x801e4700:0x8,0x801e4740:0x90,p1+36f4:c,p1+4420:12,p2+36f4:c,p2+4420:12"
 * writes per battle frame the pattern and clock (0x801e4700 / 04), the 12 x 12 map (0x801e4740) and both dancers' roots
 * and colour matrices. For every frame whose floor changed the test runs one frame of the script from the previous frame's
 * state and compares mode, clock and map; on every frame it checks each dancer's third colour column against the script's
 * light under its root (0x801e1da0: the colour << 8) of the previous game frame (two vsyncs back: the stage's
 * frame runs before the dancers move; the root one vsync back misses near the tile edges).
 *
 * With stage+40:12 appended to the regions (proprietary/re/hiro/dump_stage.bin, taken first when present) it also checks
 * the stage's light 0: its third colour column is the centre tile's colour << 8, times 3 / 5 (0x801e1e50), from the
 * frame the overlay's frame function first copies its colour matrix (column 0 2048) on.
 *
 * Capture: proprietary/re/hiro/dump_stage.bin or dump.bin (or BUST_HIRO_CAPTURE); game data, skipped without it.
 */
#include "stage_script_util.h"
#include "testutil.h"

static int failures;

static size_t BLK = 228;   /* 246 with the stage's colour matrix */
enum { STAGE_C = 228 };
#define DANCER(m, p) ((m) + 168 + 30 * (p))

/* The script's state from a frame's block: mode, clock, map. */
static void load(u8 const *const m, int const tier_prev)
{
	char src[1400];
	int n = snprintf(src, sizeof src, "local s = T.self; s.on, s.mode, s.t, s.tier_prev = true, %d, %u, %d; s.map = {", (int)(s32)rd32(m + 16),
		rd32(m + 20), tier_prev);
	for (int i = 0; i < 144; i++) {
		n += snprintf(src + n, sizeof src - (size_t)n, "%d,", m[24 + i]);
	}
	snprintf(src + n, sizeof src - (size_t)n, "} return 0");
	stage_script_do(src, 0);
}

/* Whether the script's state equals a frame's block. */
static bool same(u8 const *const m)
{
	char src[1400];
	int n = snprintf(src, sizeof src, "local s = T.self; if s.mode ~= %d or s.t ~= %u then return false end local w = {", (int)(s32)rd32(m + 16), rd32(m + 20));
	for (int i = 0; i < 144; i++) {
		n += snprintf(src + n, sizeof src - (size_t)n, "%d,", m[24 + i]);
	}
	snprintf(src + n, sizeof src - (size_t)n, "} for i = 1, 144 do if s.map[i] ~= w[i] then return false end end return true");
	return stage_script_do(src, 0) != 0;
}

/* The script's light under (x, z): 5-bit r, g, b. */
static void light(s32 const x, s32 const z, u8 rgb[3])
{
	char src[160];
	snprintf(src, sizeof src, "local c = T.M.light(T.self, %d, %d) return c[1] * 65536 + c[2] * 256 + c[3]", x, z);
	s64 const v = stage_script_do(src, 0);
	rgb[0] = (u8)(v >> 16); rgb[1] = (u8)(v >> 8); rgb[2] = (u8)v;
}

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HIRO", "stages.pattern_floor")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	char const *const env = getenv("BUST_HIRO_CAPTURE");
	blob d;
	bool have = false;
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
		have = blob_read_file(&d, p);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/hiro/dump_stage.bin", root);
		have = blob_read_file(&d, p);
		if (!have) {
			snprintf(p, sizeof p, "%s/proprietary/re/hiro/dump.bin", root);
			have = blob_read_file(&d, p);
		}
	}
	if (!have) {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	if (strstr(p, "dump_stage") || (d.size % 228 && !(d.size % 246))) {
		BLK = 246;
	}
	int stage_lit = 0, stage_ok = 0;
	int frames = (int)(d.size / BLK), steps = 0, step_ok = 0, lit = 0, lit_ok[2] = { 0, 0 }, last_tier = -1;
	int running = 0;
	for (int i = 1; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		if (last_tier < 0) {
			last_tier = (int)rd32(m0 + 8);
		}
		bool const before_setup = rd32(m0 + 16) == 0 && rd32(m0 + 20) == 0;   /* the overlay's setup (mode 1) has not run yet */
		if (before_setup) {
			running = 0; continue;
		}
		running++;
		if (memcmp(m0 + 16, m1 + 16, 8 + 144)) {
			load(m0, last_tier);
			char src[120];
			snprintf(src, sizeof src, "T.M.frame(T.self, { tier = %d }, %d) return 0", (int)rd32(m1 + 8), (int)(s32)rd32(m1 + 12));
			stage_script_do(src, 0);
			last_tier = (int)rd32(m1 + 8);
			steps++;
			if (same(m1)) {
				step_ok++;
			} else if (steps - step_ok <= 8) {
				printf("  frame %u: differs\n", rd32(m0));
			}
		}
		load(m1, 0);
		if (BLK == 246 && rds16(m1 + STAGE_C) == 2048) {   /* the stage's light 0, once the frame function has copied it */
			stage_lit++;
			s64 const v = stage_script_do("local r, g, b = T.M.stage_light(T.self) return (r * 65536 + g) * 65536 + b", 0);
			if (rds16(m1 + STAGE_C + 4) == (s16)(v >> 32) && rds16(m1 + STAGE_C + 10) == (s16)(v >> 16) && rds16(m1 + STAGE_C + 16) == (s16)v) {
				stage_ok++;
			} else if (stage_lit - stage_ok <= 4) {
				printf("  frame %u: the stage's light differs\n", rd32(m1));
			}
		}
		if (running < 4) {
			continue;   /* the dancers' blocks take the floor's colour from the setup's second frame on */
		}
		for (int k = 0; k < 2; k++) {
			u8 const *const b = DANCER(m1, k) + 12;
			s16 const c[3] = { (s16)rd16(b + 4), (s16)rd16(b + 10), (s16)rd16(b + 16) };
			if (!c[0] && !c[1] && !c[2]) {
				continue;
			}
			lit++;
			for (int w = 0; w < 2; w++) {
				u8 const *const r = DANCER(w ? m0 - BLK : m0, k);   /* the previous vsync's root, and the one before */
				u8 rgb[3];
				light((s32)rd32(r), (s32)rd32(r + 8), rgb);
				if (c[0] == rgb[0] << 8 && c[1] == rgb[1] << 8 && c[2] == rgb[2] << 8) {
					lit_ok[w]++;
				}
			}
		}
	}
	printf("floor: %d of %d changed frames step; light: %d of %d with the previous frame's root, %d two vsyncs back\n",
		step_ok, steps, lit_ok[0], lit, lit_ok[1]);
	if (step_ok != steps) {
		printf("FAIL: the floor step\n"); failures++;
	}
	if (lit_ok[1] != lit) {
		printf("FAIL: the floor's light (the previous game frame's root)\n"); failures++;
	}
	if (BLK == 246) {
		printf("the stage's light: %d of %d frames\n", stage_ok, stage_lit);
		if (stage_lit == 0 || stage_ok != stage_lit) {
			printf("FAIL: the stage's light (the centre tile)\n"); failures++;
		}
	}
	blob_free(&d);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
