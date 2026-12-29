/* test_kity_replay.c — KITY's lasers, sparks and falling sprites (scripts/stages/lasers.lua: f_801e1dc4, f_801e2618,
 * f_801e2878, f_801e2970) against a per-frame capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 7, player 1's score held across tiers 1, 2, 1, 2
 * (BD_SCORE="400:20000,1200:50000,2000:20000,2800:50000", BD_TO=3600), with
 * BD_REGIONS="0x801e4c44:0xe00,0x801e5a44:0x1200,0x801e6c44:0x8,0x8006875c:0x4,0x8006876c:0x4" writes per battle frame the
 * 128 sparks (0x1c bytes: u8 alive, on, cell; s16 fade, scale, timer, duration, position, velocity), the 128 sprites (0x24:
 * s16 alive; u8 kind, age; s16 fade, row, scale, spin, ax, az, dax, daz; s32 rx, rz; s16 cx, y, cz), the state words
 * (state, angle, done, the sprite timer), the gate and the score tier. For every frame whose block changed the test loads
 * it into the script's instance, runs one M.frame with the frame's tier and dt and compares the whole block. Freedom
 * searched on a miss: up to 512 rand draws first (the dancers and the rules draw before the stage).
 *
 * Capture: proprietary/re/kity_lasers/dump.bin (or BUST_KITY_CAPTURE); game data, skipped without it.
 */
#include "stage_script_util.h"
#include "testutil.h"

enum {
	DATA = 0xe00 + 0x1200 + 8,
	BLK = 16 + DATA + 4 + 4,
};
#define SPK(m, k) ((m) + 16 + 0x1c * (k))
#define SPR(m, k) ((m) + 16 + 0xe00 + 0x24 * (k))
#define ST(m) ((m) + 16 + 0x2000)
#define TIER(m) ((m) + 16 + DATA + 4)[0]

static int s(u8 const *const p) { return (s16)rd16(p); }

/* The block as a Lua table constructor in the script's layout. */
static void state_lua(u8 const *const m, char *o)
{
	u8 const *const w = ST(m);
	o += sprintf(o, "{ state = %d, angle = %d, done = %s, timer = %d, sparks = { ", s(w), s(w + 2), s(w + 4) ? "true" : "false", s(w + 6));
	for (int k = 0; k < 128; k++) {
		u8 const *const r = SPK(m, k);
		if (!r[0]) {
			o += sprintf(o, "[%d] = { alive = false }, ", k); continue;
		}
		o += sprintf(o, "[%d] = { alive = true, on = %s, cell = %d, fade = %d, scale = %d, timer = %d, dur = %d, pos = { %d, %d, %d }, "
			"vel = { %d, %d, %d } }, ", k, r[1] ? "true" : "false", r[2], s(r + 4), s(r + 6), s(r + 8), s(r + 0xa), s(r + 0xc), s(r + 0xe),
			s(r + 0x10), s(r + 0x14), s(r + 0x16), s(r + 0x18));
	}
	o += sprintf(o, "}, sprites = { ");
	for (int k = 0; k < 128; k++) {
		u8 const *const r = SPR(m, k);
		if (!s(r)) {
			o += sprintf(o, "[%d] = { alive = false }, ", k); continue;
		}
		o += sprintf(o, "[%d] = { alive = true, kind = %d, age = %d, fade = %d, row = %d, scale = %d, spin = %d, ax = %d, az = %d, "
			"dax = %d, daz = %d, rx = %d, rz = %d, cx = %d, y = %d, cz = %d }, ", k, r[2], r[3], s(r + 4), s(r + 6), s(r + 8), s(r + 0xa),
			s(r + 0xc), s(r + 0xe), s(r + 0x10), s(r + 0x12), (s32)rd32(r + 0x14), (s32)rd32(r + 0x18), s(r + 0x1c), s(r + 0x1e), s(r + 0x20));
	}
	sprintf(o, "} }");
}

/* SET(t, rng, n): the instance (as init made it: its records are kept) from a state, its rng at the captured word and n draws
 * on; SAME(want): the state words and every live record's fields (the script's own extra fields aside) */
static char const *const PRELUDE =
	"local function copy(t) if type(t) ~= 'table' then return t end local c = {} for k, v in pairs(t) do c[k] = copy(v) end return c end\n"
	"function SET(t, st, n) local s = T.self\n"
	"  for k, v in pairs(copy(t)) do\n"
	"    if k == 'sparks' or k == 'sprites' then for i, r in pairs(v) do for f, x in pairs(r) do s[k][i][f] = x end end else s[k] = v end\n"
	"  end s.rng = bust.math.rng(0) s.rng:set(st)\n"
	"  for _ = 1, n do s.rng:next() end end\n"
	"local function eq(a, b) if type(a) ~= 'table' then return a == b end if type(b) ~= 'table' then return false end\n"
	"  for k, v in pairs(a) do if not eq(v, b[k]) then return false end end return true end\n"
	"function SAME(w) local s = T.self\n"
	"  for _, k in ipairs { 'state', 'angle', 'done', 'timer' } do if s[k] ~= w[k] then return false end end\n"
	"  for _, set in ipairs { 'sparks', 'sprites' } do for i = 0, 127 do local a, b = w[set][i], s[set][i]\n"
	"    if a.alive or b.alive then if not eq(a, b) then return false end end end end\n"
	"  return true end\n";

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "KITY", "stages.lasers")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do(PRELUDE, 0);
	stage_script_do("T.M.init(T.self, {}) return 0", 0);
	char const *const env = getenv("BUST_KITY_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/kity_lasers/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	static char t0[120000], t1[120000], src[242000];
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, searched = 0, sweeps = 0, spawns = 0;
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
		if (s(ST(m1)) == 1) {
			sweeps++;
		}
		for (int k = 0; k < 128; k++) {
			if ((SPK(m1, k)[0] && !SPK(m0, k)[0]) || (s(SPR(m1, k)) && !s(SPR(m0, k)))) {
				spawns++; break;
			}
		}
		steps++;
		if (done) {
			ok++;
		} else if (steps - ok <= 10) {
			printf("  frame %u (state %d -> %d, tier %d) differs\n", rd32(m0), s(ST(m0)), s(ST(m1)), TIER(m1));
		}
	}
	printf("lasers: %d of %d changed frames step (%d sweeps begin, %d frames spawn, %d with rand draws first)\n", ok, steps, sweeps, spawns, searched);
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
