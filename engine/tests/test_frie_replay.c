/* test_frie_replay.c — FRIE's stage show (scripts/stages/wind_show.lua with FRIE's parameters) against a per-frame capture.
 *
 * tools/trace/battle_dump.lua on stage 2, player 1's score at tier 1 from battle frame 200 and tier 2 from 700, with
 * BD_REGIONS="0x801e56a0:0x5a0,0x801e4ba0:0xb00,0x801e5c40:0x80,0x801e5cc0:0x40,p1+36f4:c,p2+36f4:c" writes per battle frame
 * the twenty props (0x48 bytes: +0 alive, +1 state, +2 node, +4 timer, +8 angles, +0x18 angular speeds, +0x28 position,
 * +0x38 velocity), the 64 wind slots (0x2c: +0 alive, +1 type, +3 cell, +4 size, +8 angle, +0xa spin, +0xc position, +0x1c
 * velocity), the three rocking nodes (0x2c: +0 active, +2 node, +4 centre, +0xc amplitude, +0x14 phase, +0x1c rate, +0x24
 * output; the third's last output word lies past the region), the show's words (0x801e5cc8 progress, 5ccc the cue timer,
 * 5cd0 the mode, 5cd2 the cue index, 5cf0 the light set's word) and both dancers' A_POS. For every frame whose state changed
 * the test loads it into the script's instance, runs one step (the next frame's tier and dt, the dancers' x / z) and compares
 * the whole state, the random words included (the stage draws first after the captured seed). Freedom searched on a miss: up
 * to 512 rand draws first and the dancers' positions of either frame.
 *
 * Capture: proprietary/re/frie/dump.bin (or BUST_FRIE_CAPTURE); game data, skipped without it.
 */
#include "stage_script_util.h"
#include "testutil.h"

enum { BLK = 16 + 0x5a0 + 0xb00 + 0x80 + 0x40 + 0x18 };
#define PROP(m, k) ((m) + 16 + 0x48 * (k))
#define WIND(m, k) ((m) + 16 + 0x5a0 + 0x2c * (k))
#define ROCK(m, k) ((m) + 16 + 0x5a0 + 0xb00 + 0x2c * (k))
#define WORD(m, a) ((m) + 16 + 0x5a0 + 0xb00 + 0x80 + ((a) - 0x801e5cc0u))
#define DPOS(m, p) ((m) + 16 + 0x5a0 + 0xb00 + 0x80 + 0x40 + 12 * (p))
enum { STATE = 16 + 0x5a0 + 0xb00 + 0x80 + 0x40 };   /* the bytes compared for a change: everything but the dancers */

static int v32(char *o, char const *const name, u8 const *const p)
{
	return sprintf(o, "%s = { %d, %d, %d }, ", name, (s32)rd32(p), (s32)rd32(p + 4), (s32)rd32(p + 8));
}

static int v16(char *o, char const *const name, u8 const *const p, int n)
{
	int k = sprintf(o, "%s = { ", name);
	for (int i = 0; i < n; i++) {
		k += sprintf(o + k, "%d, ", (s16)rd16(p + 2 * i));
	}
	return k + sprintf(o + k, "}, ");
}

/* A block's show state as a Lua table constructor in the script's layout. */
static void state_lua(u8 const *const m, char *o)
{
	o += sprintf(o, "{ progress = %d, snd_timer = %d, mode = %d, snd = %d, light3 = %s, prop = { ", (s32)rd32(WORD(m, 0x801e5cc8u)),
		(s32)rd32(WORD(m, 0x801e5cccu)), (s16)rd16(WORD(m, 0x801e5cd0u)), (s16)rd16(WORD(m, 0x801e5cd2u)), *WORD(m, 0x801e5cf0u) ? "true" : "false");
	for (int k = 0; k < 20; k++) {
		u8 const *const p = PROP(m, k);
		o += sprintf(o, "[%d] = { alive = %s, state = %d, node = %d, timer = %d, ", k, p[0] ? "true" : "false", p[1], (s16)rd16(p + 2), (s32)rd32(p + 4));
		o += v32(o, "ang", p + 8);
		o += v32(o, "angvel", p + 0x18);
		o += v32(o, "pos", p + 0x28);
		o += v32(o, "vel", p + 0x38);
		o += sprintf(o, "}, ");
	}
	o += sprintf(o, "}, debris = { ");
	for (int k = 0; k < 64; k++) {
		u8 const *const d = WIND(m, k);
		o += sprintf(o, "[%d] = { alive = %s, type = %d, idx = %d, size = %d, angle = %d, rot = %d, ", k, d[0] ? "true" : "false", d[1], d[3],
			(s16)rd16(d + 4), (s16)rd16(d + 8), (s16)rd16(d + 0xa));
		o += v32(o, "pos", d + 0xc);
		o += v32(o, "vel", d + 0x1c);
		o += sprintf(o, "}, ");
	}
	o += sprintf(o, "}, orbit = { ");
	for (int k = 0; k < 3; k++) {
		u8 const *const r = ROCK(m, k);
		u16 const ph[3] = { rd16(r + 0x14), rd16(r + 0x16), rd16(r + 0x18) };
		o += sprintf(o, "[%d] = { active = %s, node = %d, ", k, rd16(r) ? "true" : "false", (s16)rd16(r + 2));
		o += v16(o, "c", r + 4, 3);
		o += v16(o, "amp", r + 0xc, 3);
		o += sprintf(o, "phase = { %u, %u, %u }, ", ph[0], ph[1], ph[2]);
		o += v16(o, "rate", r + 0x1c, 3);
		o += v16(o, "out", r + 0x24, k < 2 ? 3 : 2);   /* the third's last word is past the region */
		o += sprintf(o, "}, ");
	}
	sprintf(o, "} }");
}

/* SET(F, rng, n): the instance from a state, its rng at the captured word and n draws on; SAME(W): the live records and the
 * words match (a freed slot keeps its old bytes). */
static char const *const PRELUDE =
	"local function copy(t) if type(t) ~= 'table' then return t end local c = {} for k, v in pairs(t) do c[k] = copy(v) end return c end\n"
	"local function eq(a, b) if type(a) ~= 'table' then return a == b end for k, v in pairs(a) do if not eq(v, b[k]) then return false end end return true end\n"
	"local WORDS = { 'progress', 'snd_timer', 'mode', 'snd', 'light3' }\n"
	"function SET(F, st, n) local s = T.self\n"
	"  for _, f in ipairs(WORDS) do s[f] = F[f] end\n"
	"  for k = 0, 19 do s.prop[k] = copy(F.prop[k]) end\n"
	"  for k = 0, 63 do s.debris[k] = copy(F.debris[k]) end\n"
	"  for k = 0, 2 do local o = copy(F.orbit[k]) if #o.out < 3 then o.out[3] = s.orbit[k].out[3] end s.orbit[k] = o end\n"
	"  s.rng = bust.math.rng(0) s.rng:set(st) for _ = 1, n do s.rng:next() end end\n"
	"function SAME(W) local s = T.self\n"
	"  for _, f in ipairs(WORDS) do if s[f] ~= W[f] then return false end end\n"
	"  for k = 0, 19 do local a, b = s.prop[k], W.prop[k] if (a.alive or b.alive) and not eq(b, a) then return false end end\n"
	"  for k = 0, 63 do local a, b = s.debris[k], W.debris[k] if (a.alive or b.alive) and not eq(b, a) then return false end end\n"
	"  for k = 0, 2 do if not eq(W.orbit[k], s.orbit[k]) then return false end end\n"
	"  return true end\n";

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "FRIE", "stages.wind_show")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do("T.M.setup(T.self, (function() local r = {} for i = 1, 20 do r[i] = { 0, 0, 0 } end return r end)()) return 0", 0);
	stage_script_do(PRELUDE, 0);
	char const *const env = getenv("BUST_FRIE_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/frie/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	static char f0[80000], f1[80000], src[170000];
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, searched = 0, kicks = 0, flown = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1 || !memcmp(m0 + 16, m1 + 16, STATE - 16)) {
			continue;
		}
		if (rd16(PROP(m0, 0) + 2) == 0 && rd16(PROP(m0, 1) + 2) == 0) {
			continue;   /* the props' nodes not set: before the setup */
		}
		state_lua(m0, f0);
		state_lua(m1, f1);
		snprintf(src, sizeof src, "S0 = %s W1 = %s return 0", f0, f1);
		stage_script_do(src, 0);
		bool done = false;
		for (int n = 0; n <= 512; n++) {
			if (done) {
				break;
			}
			for (int which = 0; which < 2; which++) {
				if (done) {
					break;
				}
				u8 const *const dm = which ? m0 : m1;
				snprintf(src, sizeof src, "SET(S0, %u, %d) T.M.step(T.self, %d, %d, { { %d, %d }, { %d, %d } }) return SAME(W1)", rd32(m0 + 4), n,
					(int)rd32(m1 + 8), (int)(s32)rd32(m1 + 12), (s32)rd32(DPOS(dm, 0)), (s32)rd32(DPOS(dm, 0) + 8), (s32)rd32(DPOS(dm, 1)),
					(s32)rd32(DPOS(dm, 1) + 8));
				if (stage_script_do(src, 0) == 1) {
					done = true;
					if (n) {
						searched++;
					}
				}
			}
		}
		for (int k = 0; k < 20; k++) {
			if (rd32(PROP(m1, k) + 4) == 0x3c && rd32(PROP(m0, k) + 4) != 0x3c) {
				kicks++;
			}
			if (PROP(m1, k)[1] >= 3 && PROP(m0, k)[1] < 3) {
				flown++;
			}
		}
		steps++;
		if (done) {
			ok++;
		} else if (steps - ok <= 10) {
			printf("  frame %u differs\n", rd32(m0));
		}
	}
	printf("show: %d of %d changed frames step, the random words included (%d with rand draws first); %d kicks, %d props flown off\n",
		ok, steps, searched, kicks, flown);
	blob_free(&d);
	if (ok != steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
