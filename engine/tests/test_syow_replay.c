/* test_syow_replay.c — SYOW's show (scripts/stages/beat_sparks.lua with SYOW's parameters: the sparks, the swing, the
 * puppet) against a per-frame capture.
 *
 * tools/trace/battle_dump.lua on stage 5, player 1's score held across tiers 1, 2, 1, 2, with
 * BD_REGIONS="0x801e5034:0xc00,0x801e5c34:0x80,0x801e5ce4:0x20,0x8006875c:0x4" writes per battle frame the 96 sparks (0x20
 * bytes at 0x801e5034), the puppet's block (0x801e5c34), the beat count, the timers and the swing (0x801e5ce4..0x801e5d00)
 * and the gate. For every frame whose state changed the test loads it into the script's instance, runs one step (the beat and
 * free-play bits from the gate) and compares the whole state. Freedom searched on a miss: up to 512 rand draws first (the
 * dancers and the rules draw before the stage).
 *
 * Capture: proprietary/re/syow/dump.bin (or BUST_SYOW_CAPTURE); game data, skipped without it.
 */
#include "stage_script_util.h"
#include "testutil.h"

enum { BLK = 16 + 0xc00 + 0x80 + 0x20 + 4 };
#define SPK(m, k) ((m) + 16 + 0x20 * (k))
#define PUP(m) ((m) + 16 + 0xc00)
#define CNT(m, a) ((m) + 16 + 0xc80 + ((a) - 0x801e5ce4u))
#define GATE(m) ((m) + 16 + 0xca0)
enum { SPARKS = 96 };

static int put(char *o, char const *const name, u8 const *const p)
{
	return sprintf(o, "%s = { %d, %d, %d }, ", name, (s16)rd16(p), (s16)rd16(p + 2), (s16)rd16(p + 4));
}

/* The block's state as a Lua table constructor in the script's layout. */
static void state_lua(u8 const *const m, char *o)
{
	o += sprintf(o, "{ spark = { ");
	for (int k = 0; k < SPARKS; k++) {
		u8 const *const r = SPK(m, k);
		o += sprintf(o, "[%d] = { alive = %s, kind = %d, bounces = %d, idx = %d, row = %d, size = %d, grav = %d, angle = %d, rot = %d, ", k,
			r[0] ? "true" : "false", r[1], r[2], r[3], (s16)rd16(r + 4), (s16)rd16(r + 8), (s16)rd16(r + 0xa), rd16(r + 0xc), (s16)rd16(r + 0xe));
		o += put(o, "pos", r + 0x10);
		o += put(o, "vel", r + 0x18);
		o += sprintf(o, "}, ");
	}
	u8 const *const q = PUP(m);
	o += sprintf(o, "}, beats = %d, t_confetti = %d, t_burst = %d, swing = %d, pstate = %d, pstep = %d, r7 = %d, r5 = %d, pcount = %d, ",
		(s32)rd32(CNT(m, 0x801e5ce4u)), (s32)rd32(CNT(m, 0x801e5ce8u)), (s32)rd32(CNT(m, 0x801e5cecu)), (s32)rd32(CNT(m, 0x801e5d00u)),
		q[1], q[3], (s16)rd16(q + 4), (s16)rd16(q + 6), (s32)rd32(q + 8));
	static char const *const v[6] = { "pos", "tgt", "rest", "vel", "eul", "etgt" };
	for (int k = 0; k < 6; k++) {
		o += put(o, v[k], q + 0xc + 8 * k);
	}
	static char const *const lm[4] = { "acur", "atgt", "bcur", "btgt" };
	for (int k = 0; k < 4; k++) {
		o += sprintf(o, "%s = { ", lm[k]);
		for (int j = 0; j < 2; j++) {
			u8 const *const r = q + 0x3c + 0x10 * k + 8 * j;
			o += sprintf(o, "{ %d, %d, %d }, ", (s16)rd16(r), (s16)rd16(r + 2), (s16)rd16(r + 4));
		}
		o += sprintf(o, "}, ");
	}
	sprintf(o, "}");
}

/* SET(t, rng, n): the instance from a state, its rng at the captured word and n draws on; SAME(want): the whole state
 * matches (the dead sparks' words aside) */
static char const *const PRELUDE =
	"local function copy(t) if type(t) ~= 'table' then return t end local c = {} for k, v in pairs(t) do c[k] = copy(v) end return c end\n"
	"function SET(t, st, n) local s = T.self for k, v in pairs(copy(t)) do s[k] = v end s.rng = bust.math.rng(0) s.rng:set(st) for _ = 1, n do s.rng:next() end end\n"
	"local function eq(a, b) if type(a) ~= 'table' then return a == b end for k, v in pairs(a) do if not eq(v, b[k]) then return false end end return true end\n"
	"function SAME(w) local s = T.self for k = 0, 95 do local a, b = s.spark[k], w.spark[k] if a.alive or b.alive then if not eq(b, a) then return false end end end\n"
	"  for k, v in pairs(w) do if k ~= 'spark' and not eq(v, s[k]) then return false end end return true end\n";

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "SYOW", "stages.beat_sparks")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do(PRELUDE, 0);
	char const *const env = getenv("BUST_SYOW_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/syow/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	static char t0[40000], t1[40000], src[82000];
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, searched = 0, random_frames = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1 || !memcmp(m0 + 16, m1 + 16, 0xca0)) {
			continue;
		}
		if (PUP(m0)[0x1c] == 0 && PUP(m0)[0x1e] == 0 && PUP(m0)[0x20] == 0) {
			continue;   /* the puppet's rest not set: before the setup */
		}
		state_lua(m0, t0);
		state_lua(m1, t1);
		snprintf(src, sizeof src, "S0 = %s W1 = %s return 0", t0, t1);
		stage_script_do(src, 0);
		u32 const g = rd32(GATE(m1));
		bool done = false;
		for (int n = 0; n <= 512; n++) {
			if (done) {
				break;
			}
			snprintf(src, sizeof src, "SET(S0, %u, %d) T.M.step(T.self, %d, %d, %s, %s) return SAME(W1)", rd32(m0 + 4), n, (int)rd32(m1 + 8),
				(int)(s32)rd32(m1 + 12), (g & 1) ? "true" : "false", (g & 0x40) ? "true" : "false");
			if (stage_script_do(src, 0) == 1) {
				done = true;
				if (n) {
					searched++;
				}
			}
		}
		/* a frame that draws fresh random words: a spark spawned or bounced, or the puppet picked a target */
		bool fresh = memcmp(PUP(m0) + 0x14, PUP(m1) + 0x14, 8) || memcmp(PUP(m0) + 0x34, PUP(m1) + 0x34, 8) ||
			memcmp(PUP(m0) + 0x4c, PUP(m1) + 0x4c, 16) || memcmp(PUP(m0) + 0x6c, PUP(m1) + 0x6c, 16) || PUP(m0)[4] != PUP(m1)[4];
		for (int k = 0; k < SPARKS; k++) {
			if (fresh) {
				break;
			}
			u8 const *const a0 = SPK(m0, k), *const a1 = SPK(m1, k);
			fresh = (a1[0] && !a0[0]) || (a1[0] && a1[2] != a0[2]);
		}
		if (!done && fresh) {
			random_frames++; continue;
		}
		steps++;
		if (done) {
			ok++;
		} else if (steps - ok <= 10) {
			printf("  frame %u gate %x differs\n", rd32(m0), g);
		}
	}
	printf("show: %d of %d changed frames step (%d with rand draws first); %d frames with fresh random words (spawns, bounces, the\n"
		"puppet's picks) differ, the shared rand()'s order between the stage and the other code not reproduced\n", ok, steps, searched, random_frames);
	blob_free(&d);
	if (ok != steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
