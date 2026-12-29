/* test_robo_replay.c — ROBO's robots (scripts/stages/walkers.lua with ROBO's parameters) against per-frame captures of the
 * real game.
 *
 * tools/trace/robo_probe.lua (ROBO_FINE) writes one 0x11c0-byte block per battle frame: u32 battle frame, the BIOS rand
 * seed (0x9010), the score tier, frame_dt, the special ROBO's x / z / A_XFORM_T.y (0x7fffffff without one), padding, then
 * the overlay's 0x801e5f00..0x801e70a0 (the flash counter, the twelve records, the 128 smoke particles, the spawner
 * words). For every pair of consecutive frames whose state changed, the test loads the first into the script's instance,
 * seeds its rand with the captured seed, runs one step and compares the whole second state.
 *
 * The gate bits come from the volume state's step (0 -> 1 at the first beat, 1 -> 2 at the stream's end). Two freedoms, searched only when the plain replay misses: up to four rand draws made before the robots' in that frame,
 * and which robots count as on screen (each on-screen step or burst cue draws a rand). Two capture artefacts are excused:
 * the frame before the overlay runs (its spawner volumes are still 0) and a frame whose tier changes in the next (the
 * probe reads the tier before the score it holds has raised it).
 *
 * The captures (proprietary/re/robo/fine_t0.bin, fine_t1.bin, fine_t2.bin, or the directory BUST_ROBO_FINE) are game
 * data; the test skips itself without them or without the EXE (the ratan2 table).
 */
#include "../src/game/tables.h"
#include "stage_script_util.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { BLOCK = 0x11c0 };
#define BASE 0x801e5f00u
#define AT(m, a) ((m) + 32 + ((a) - BASE))
enum {
	BOTS = 12,
	SMOKE = 128,
};

static int vec_lua(char *o, char const *const name, u8 const *const p, int const size)
{
	if (size == 4) {
		return sprintf(o, "%s = { %d, %d, %d }, ", name, (s32)rd32(p), (s32)rd32(p + 4), (s32)rd32(p + 8));
	}
	return sprintf(o, "%s = { %d, %d, %d }, ", name, (s16)rd16(p), (s16)rd16(p + 2), (s16)rd16(p + 4));
}

/* A block's state as a Lua table constructor in the script's layout (the frame's tier, dt, seed and special dancer too). */
static void state_lua(u8 const *const m, char *o)
{
	s32 const x = (s32)rd32(m + 16), z = (s32)rd32(m + 20), y = (s32)rd32(m + 24);
	o += sprintf(o, "{ seed = %u, tier = %d, dt = %d, ", rd32(m + 4), (int)rd32(m + 8), (int)(s32)rd32(m + 12));
	if (x != 0x7fffffff) {
		o += sprintf(o, "sp = { %d, %d, %d }, ", x, z, y);
	}
	o += sprintf(o, "flash = %u, bots = { ", rd16(AT(m, 0x801e5f10u)));
	for (int k = 0; k < BOTS; k++) {
		u8 const *const d = AT(m, 0x801e5f24u + 0x48u * (u32)k);
		o += sprintf(o, "[%d] = { alive = %s, visible = %s, kind = %d, sub = %d, side = %d, timer = %d, h0 = %d, h = %d, turn = %d, hs = %d, "
			"speed = %d, roll = %d, xrot = %d, ", k, d[0] ? "true" : "false", d[1] ? "true" : "false", d[2], d[3], (s16)rd16(d + 4),
			(s16)rd16(d + 8), (s16)rd16(d + 0xa), (s16)rd16(d + 0xc), (s16)rd16(d + 0xe), (s16)rd16(d + 0x10), (s16)rd16(d + 0x12),
			(s16)rd16(d + 0x14), (s16)rd16(d + 0x16));
		o += vec_lua(o, "pos", d + 0x18, 4);
		o += vec_lua(o, "target", d + 0x28, 4);
		o += vec_lua(o, "saved", d + 0x38, 4);
		o += sprintf(o, "}, ");
	}
	o += sprintf(o, "}, smoke = { ");
	for (int i = 0; i < SMOKE; i++) {
		u8 const *const d = AT(m, 0x801e6284u + 0x1cu * (u32)i);
		o += sprintf(o, "[%d] = { alive = %s, visible = %s, frame = %d, abr = %d, bright = %d, size = %d, delay = %d, life = %d, ", i,
			d[0] ? "true" : "false", d[1] ? "true" : "false", d[2], d[3], (s16)rd16(d + 4), (s16)rd16(d + 6), (s16)rd16(d + 8), (s16)rd16(d + 0xa));
		o += vec_lua(o, "pos", d + 0xc, 2);
		o += vec_lua(o, "vel", d + 0x14, 2);
		o += sprintf(o, "}, ");
	}
	u8 const *const w = AT(m, 0x801e7084u);
	sprintf(o, "}, timer = %d, spawn_state = %d, spawn_side = %d, burst = %s, vol_state = %d, vol = %d, vol_dir = %d, vol2 = %d, vol2_dir = %d }",
		(s32)rd32(w), w[4], w[5], w[6] ? "true" : "false", (s16)rd16(w + 8), (s16)rd16(w + 10), (s16)rd16(w + 12), (s16)rd16(w + 14), (s16)rd16(w + 16));
}

/* LOAD(F): the instance from a state; SAME(W): the live records and the words match (a freed record keeps its old bytes);
 * TRY(F, W, draws, mask): one step after `draws` rand draws with the robots' on-screen answers from `mask` in call order
 * (the gate bit the volume state's step implies: the first beat 0 -> 1, the stream's end 1 -> 2); REPLAY: 1 plain, 2
 * searched, 0 a miss. */
static char const *const PRELUDE =
	"local function copy(t) if type(t) ~= 'table' then return t end local c = {} for k, v in pairs(t) do c[k] = copy(v) end return c end\n"
	"local function eq(a, b) if type(a) ~= 'table' then return a == b end for k, v in pairs(a) do if not eq(v, b[k]) then return false end end return true end\n"
	"local TABLES = { node = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, row = { 0, 0, 4, 5, 2, 3, 6, 7, 8, 9, 10, 11 }, cue = { 0, 0, 0, 0, 0 } }\n"
	"local WORDS = { 'flash', 'timer', 'spawn_state', 'spawn_side', 'burst', 'vol_state', 'vol', 'vol_dir', 'vol2', 'vol2_dir' }\n"
	"local ON = T.M.onscreen\n"
	"function LOAD(F) local s = T.self T.M.setup(s, TABLES)\n"
	"  for k = 0, 11 do for f, v in pairs(F.bots[k]) do s.bot[k][f] = copy(v) end end\n"
	"  for i = 0, 127 do for f, v in pairs(F.smoke[i]) do s.smoke[i][f] = copy(v) end end\n"
	"  for _, f in ipairs(WORDS) do s[f] = F[f] end s.rng:set(F.seed) end\n"
	"function SAME(W) local s = T.self\n"
	"  for k = 0, 11 do local a, b = s.bot[k], W.bots[k] if (a.alive or b.alive) and not eq(b, a) then return false end end\n"
	"  for i = 0, 127 do local a, b = s.smoke[i], W.smoke[i] if (a.alive or b.alive) and not eq(b, a) then return false end end\n"
	"  for _, f in ipairs(WORDS) do if s[f] ~= W[f] then return false end end return true end\n"
	"function TRY(F, W, draws, mask) LOAD(F) for _ = 1, draws do T.self.rng:next() end\n"
	"  local i = 0 T.M.onscreen = function() local v = ((mask >> (i & 31)) & 1) == 1 i = i + 1 return v end\n"
	"  local gate = W.vol_state == F.vol_state + 1 and (F.vol_state == 0 and bust.gate.beat or bust.gate.stream_end) or 0\n"
	"  T.M.step(T.self, F.tier, F.dt, gate, F.sp) T.M.onscreen = ON return SAME(W) end\n"
	"function REPLAY(F, W) if TRY(F, W, 0, 0) then return 1 end\n"
	"  for mask = 0, 1023 do for d = 0, 4 do if TRY(F, W, d, mask) then return 2 end end end return 0 end\n";

static int count_kind[5], pairs, plain, searched, excused;

static void check_capture(char const *const path)
{
	blob b;
	if (!blob_read_file(&b, path)) {
		printf("no capture %s; skipped\n", path); return;
	}
	int n = (int)(b.size / BLOCK), matched = 0, total = 0;
	for (int f = 0; f + 1 < n; f++) {
		u8 const *const m0 = b.data + (size_t)f * BLOCK, *const m1 = m0 + BLOCK;
		if (rd32(m1) != rd32(m0) + 1 || memcmp(m0 + 32, m1 + 32, BLOCK - 32) == 0) {
			continue;
		}
		static char f0[60000], f1[60000], src[130000];
		state_lua(m0, f0);
		state_lua(m1, f1);
		snprintf(src, sizeof src, "return REPLAY(%s, %s)", f0, f1);
		total++;
		int const r = (int)stage_script_do(src, 0);
		bool const ok = r != 0;
		if (r == 1) {
			plain++;
		}
		if (r == 2) {
			searched++;
		}
		int const tier0 = (int)rd32(m0 + 8), tier1 = (int)rd32(m1 + 8);
		if (!ok && (rd16(AT(m0, 0x801e7084u) + 10) == 0 || tier0 != tier1)) {
			excused++; continue;
		}
		CHECK(ok, "%s: battle frame %u does not replay to the next", path, rd32(m0));
		if (!ok) {
			continue;
		}
		matched++;
		for (int k = 0; k < BOTS; k++) {
			u8 const *const d = AT(m0, 0x801e5f24u + 0x48u * (u32)k);
			if (d[0] && d[2] < 5) {
				count_kind[d[2]]++;
			}
		}
	}
	pairs += total;
	printf("%s: %d of %d changed frames replay\n", path, matched, total);
	blob_free(&b);
}

int main(int const argc, char **const argv)
{
	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no SCES_013.13 in the disc tree; the test is skipped\nOK\n");
		return 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "the tables load (and set ratan2's)");
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "ROBO", "stages.walkers")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do(PRELUDE, 0);
	char dir[1100];
	char const *const env = getenv("BUST_ROBO_FINE");
	char root[1024];
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/robo", root);
	} else {
		printf("no captures; the test is skipped\nOK\n"); return 0;
	}
	static char const *names[] = { "fine_t0.bin", "fine_t1.bin", "fine_t2.bin" };
	for (int i = 0; i < 3; i++) {
		char p[1200];
		snprintf(p, sizeof p, "%s/%s", dir, names[i]);
		check_capture(p);
	}
	printf("%d pairs: %d plain, %d with draws / on-screen robots searched, %d capture artefacts; robot-frames by kind %d %d %d %d %d\n",
		pairs, plain, searched, excused, count_kind[0], count_kind[1], count_kind[2], count_kind[3], count_kind[4]);
	CHECK(excused <= 4, "%d capture artefacts excused (expect at most 4)", excused);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
