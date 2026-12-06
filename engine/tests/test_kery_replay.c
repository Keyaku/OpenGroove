/* test_kery_replay.c — KERY's bottle drops (scripts/stages/bottle.lua M.drops: f_801e3080, f_801e36c0, f_801e3388)
 * against a per-frame capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 4, player 1's score held across tiers 1, 2, 1, 2
 * (BD_SCORE="400:20000,1200:50000,2000:20000,2800:50000", BD_TO=3600), with
 * BD_REGIONS="0x801e3ad8:0x1e00,0x801e58d8:0x10,0x801e3a98:0x40,0x8006875c:0x4" writes per battle frame the two groups of
 * 64 drops (0x3c bytes each), the state words (0x801e58d8: state, dead count, count, heading, a; 0x801e58e6 the pour's
 * flag), the block holding the teat (0x801e3ac8 / cc / d0) and the gate. For every frame whose drops or counters changed
 * while the flag was up, the test loads the frame into the script's instance (the teat from the next frame: the pour sets
 * it before the drops run), runs one M.drops step with the frame's dt and compares the drops and counters. Freedom searched
 * on a miss: up to 512 rand draws first (the dancers and the rules draw before the stage).
 *
 * Capture: proprietary/re/kery_drops/dump.bin (or BUST_KERY_CAPTURE); game data, skipped without it.
 */
#include "stage_script_util.h"
#include "testutil.h"

enum { BLK = 16 + 0x1e00 + 0x10 + 0x40 + 4 };
#define DROP(m, g, i) ((m) + 16 + 0xf00 * (g) + 0x3c * (i))
#define W(m, a) ((m) + 16 + 0x1e00 + ((a) - 0x801e58d8u))
#define TEAT(m) ((m) + 16 + 0x1e00 + 0x10 + 0x30)

/* The frame's drop state as a Lua table constructor in the script's layout. */
static void state_lua(u8 const *const m, u8 const *const teat_from, char *o)
{
	o += sprintf(o, "{ count = %d, dead = %d, heading = %d, flag = %d, teat = { %d, %d, %d }, drops = { ", (s16)rd16(W(m, 0x801e58dcu)),
		(s16)rd16(W(m, 0x801e58dau)), (s16)rd16(W(m, 0x801e58deu)), W(m, 0x801e58e6u)[0], (s32)rd32(TEAT(teat_from)),
		(s32)rd32(TEAT(teat_from) + 4), (s32)rd32(TEAT(teat_from) + 8));
	for (int g = 0; g < 2; g++) {
		o += sprintf(o, "[%d] = { ", g);
		for (int i = 0; i < 64; i++) {
			u8 const *const r = DROP(m, g, i);
			if (!r[0x38]) {
				continue;
			}
			o += sprintf(o, "[%d] = { x = %d, y = %d, z = %d, vx = %d, vz = %d, sx = %d, vy = %d, sz = %d, fade = %d, min = %d, phase = %d }, ",
				i, (s32)rd32(r), (s32)rd32(r + 4), (s32)rd32(r + 8), (s32)rd32(r + 0x10), (s32)rd32(r + 0x18), (s32)rd32(r + 0x20),
				(s32)rd32(r + 0x24), (s32)rd32(r + 0x28), (s16)rd16(r + 0x30), (s16)rd16(r + 0x32), (s16)rd16(r + 0x34));
		}
		o += sprintf(o, "}, ");
	}
	sprintf(o, "} }");
}

/* SET(t, rng, n): the instance from a state, its rng at the captured word and n draws on; SAME(want): the counters and
 * every drop the capture holds alive (the script's fields the record does not hold aside) */
static char const *const PRELUDE =
	"local function copy(t) if type(t) ~= 'table' then return t end local c = {} for k, v in pairs(t) do c[k] = copy(v) end return c end\n"
	"function SET(t, st, n) local s = T.self for k, v in pairs(copy(t)) do s[k] = v end s.now = nil s.rng = bust.math.rng(0) s.rng:set(st)\n"
	"  for _ = 1, n do s.rng:next() end end\n"
	"function SAME(w) local s = T.self\n"
	"  for _, k in ipairs { 'count', 'dead', 'heading', 'flag' } do if s[k] ~= w[k] then return false end end\n"
	"  for g = 0, 1 do for i, d in pairs(w.drops[g]) do local e = s.drops[g][i] if not e then return false end\n"
	"    for k, v in pairs(d) do if e[k] ~= v then return false end end end end\n"
	"  return true end\n";

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "KERY", "stages.bottle")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do(PRELUDE, 0);
	char const *const env = getenv("BUST_KERY_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/kery_drops/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	static char t0[60000], t1[60000], src[122000];
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, searched = 0, spawns = 0, pours = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		if (!W(m1, 0x801e58e6u)[0] && !W(m0, 0x801e58e6u)[0]) {
			continue;   /* the pour's flag down: no drops run */
		}
		if (!memcmp(m0 + 16, m1 + 16, 0x1e00) && !memcmp(W(m0, 0x801e58dau), W(m1, 0x801e58dau), 6)) {
			continue;
		}
		if (!W(m0, 0x801e58e6u)[0]) {
			pours++; continue;
		}   /* the flag rises inside f_801e2c04 this frame: not the drops' step */
		state_lua(m0, m1, t0);
		state_lua(m1, m1, t1);
		snprintf(src, sizeof src, "S0 = %s W1 = %s return 0", t0, t1);
		stage_script_do(src, 0);
		int const dt = (int)rd32(m1 + 12);
		bool done = false;
		for (int n = 0; n <= 512; n++) {
			if (done) {
				break;
			}
			snprintf(src, sizeof src, "SET(S0, %u, %d) T.M.drops(T.self, %d) return SAME(W1) and 1 or 0", rd32(m0 + 4), n, dt);
			if (stage_script_do(src, 0) == 1) {
				done = true;
				if (n) {
					searched++;
				}
			}
		}
		if (rd16(W(m1, 0x801e58dcu)) != rd16(W(m0, 0x801e58dcu))) {
			spawns++;
		}
		steps++;
		if (done) {
			ok++;
		} else if (steps - ok <= 10) {
			printf("  frame %u (count %d -> %d, dead %d -> %d) differs\n", rd32(m0), (s16)rd16(W(m0, 0x801e58dcu)),
				(s16)rd16(W(m1, 0x801e58dcu)), (s16)rd16(W(m0, 0x801e58dau)), (s16)rd16(W(m1, 0x801e58dau)));
		}
	}
	printf("drops: %d of %d changed frames step (%d with spawns, %d with rand draws first); %d pours start\n", ok, steps, spawns, searched, pours);
	blob_free(&d);
	if (!steps) {
		printf("FAIL: no pour in the capture\n"); return 1;
	}
	if (ok != steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
