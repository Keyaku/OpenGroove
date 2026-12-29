/* test_stri_replay.c — STRI's drops (scripts/stages/splash_drops.lua: f_801e1d74, f_801e1e60, f_801e1fd4) against a
 * per-frame capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 1, player 1's score held across tiers 1, 2, 1, 2
 * (BD_SCORE="400:20000,1200:50000,2000:20000,2800:50000", BD_TO=3600), with
 * BD_REGIONS="0x801e2b44:0xc00,0x801e3744:0x4,0x8006875c:0x4,0x8006876c:0x4" writes per battle frame the 96 drops (0x20
 * bytes: u8 alive, state; s16 cell, brightness, size; s32 speed, delay; s16 position, pad, velocity), the burst timer, the
 * gate and the score tier. For every frame whose block changed the test loads it into the script's instance, runs one
 * M.frame with the frame's tier and dt and compares the whole block. Freedom searched on a miss: up to 512 rand draws
 * first (the dancers and the rules draw before the stage).
 *
 * Capture: proprietary/re/stri_particles/dump.bin (or BUST_STRI_CAPTURE); game data, skipped without it.
 */
#include "stage_script_util.h"
#include "testutil.h"

enum {
	DATA = 0xc00 + 4,
	BLK = 16 + DATA + 4 + 4,
};
#define DROP(m, k) ((m) + 16 + 0x20 * (k))
#define TIMER(m) ((m) + 16 + 0xc00)
#define TIER(m) ((m) + 16 + DATA + 4)[0]

static int s(u8 const *const p) { return (s16)rd16(p); }

/* The block as a Lua table constructor in the script's layout. */
static void state_lua(u8 const *const m, char *o)
{
	o += sprintf(o, "{ timer = %d, drops = { ", s(TIMER(m)));
	for (int k = 0; k < 96; k++) {
		u8 const *const r = DROP(m, k);
		if (!r[0]) {
			o += sprintf(o, "[%d] = { alive = false }, ", k); continue;
		}
		o += sprintf(o, "[%d] = { alive = true, state = %d, cell = %d, bright = %d, size = %d, speed = %d, delay = %d, pos = { %d, %d, %d }, "
			"vel = { %d, %d, %d } }, ", k, r[1], s(r + 2), s(r + 4), rd16(r + 6), (s32)rd32(r + 8), (s32)rd32(r + 0xc), s(r + 0x10),
			s(r + 0x12), s(r + 0x14), s(r + 0x18), s(r + 0x1a), s(r + 0x1c));
	}
	sprintf(o, "} }");
}

/* SET(t, rng, n): the instance (as init made it: its records are kept) from a state, its rng at the captured word and n
 * draws on; SAME(want): the timer and every live record's fields (the script's own extra fields aside) */
static char const *const PRELUDE =
	"local function copy(t) if type(t) ~= 'table' then return t end local c = {} for k, v in pairs(t) do c[k] = copy(v) end return c end\n"
	"function SET(t, st, n) local s = T.self\n"
	"  for k, v in pairs(copy(t)) do\n"
	"    if k == 'drops' then for i, r in pairs(v) do for f, x in pairs(r) do s[k][i][f] = x end end else s[k] = v end\n"
	"  end s.rng = bust.math.rng(0) s.rng:set(st)\n"
	"  for _ = 1, n do s.rng:next() end end\n"
	"local function eq(a, b) if type(a) ~= 'table' then return a == b end if type(b) ~= 'table' then return false end\n"
	"  for k, v in pairs(a) do if not eq(v, b[k]) then return false end end return true end\n"
	"function SAME(w) local s = T.self if s.timer ~= w.timer then return false end\n"
	"  for i = 0, 95 do local a, b = w.drops[i], s.drops[i] if a.alive or b.alive then if not eq(a, b) then return false end end end\n"
	"  return true end\n";

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "STRI", "stages.splash_drops")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do(PRELUDE, 0);
	stage_script_do("T.M.init(T.self, {}) return 0", 0);
	char const *const env = getenv("BUST_STRI_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/stri_particles/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	static char t0[60000], t1[60000], src[122000];
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, searched = 0, bursts = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1 || !memcmp(m0 + 16, m1 + 16, DATA)) {
			continue;
		}
		state_lua(m0, t0);
		state_lua(m1, t1);
		snprintf(src, sizeof src, "S0 = %s W1 = %s return 0", t0, t1);
		stage_script_do(src, 0);
		int const dt = (int)rd32(m1 + 12);
		bool done = false;
		for (int n = 0; n <= 512; n++) {
			if (done) {
				break;
			}
			snprintf(src, sizeof src, "SET(S0, %u, %d) T.M.frame(T.self, { tier = %d, tick = %u }, %d) return SAME(W1) and 1 or 0", rd32(m0 + 4), n,
				TIER(m1), rd32(m1) * 2, dt);
			if (stage_script_do(src, 0) == 1) {
				done = true;
				if (n) {
					searched++;
				}
			}
		}
		if (s(TIMER(m1)) > s(TIMER(m0))) {
			bursts++;
		}
		steps++;
		if (done) {
			ok++;
		} else if (steps - ok <= 10) {
			printf("  frame %u (timer %d -> %d, tier %d) differs\n", rd32(m0), s(TIMER(m0)), s(TIMER(m1)), TIER(m1));
		}
	}
	printf("drops: %d of %d changed frames step (%d bursts, %d with rand draws first)\n", ok, steps, bursts, searched);
	blob_free(&d);
	if (!steps) {
		printf("FAIL: nothing changed in the capture\n"); return 1;
	}
	if (ok != steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
