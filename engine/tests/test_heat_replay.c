/* test_heat_replay.c — HEAT's video wall (scripts/stages/video_wall.lua with HEAT's parameters) against a per-frame capture
 * of the real game.
 *
 * tools/trace/battle_dump.lua on stage 0, player 1's score held across tiers 1, 2, 1, 2, with
 * BD_REGIONS="0x801e5734:0x100,0x801e5834:0x8,0x801e5844:0xd80,0x801e69b4:0x4,0x80077534:0x4" writes per battle frame the
 * lit flags (0x801e5734[wall * 0x80 + panel * 0x10 + tile]), lit_any / pending (0x801e5834 / 35), the next spark slot
 * (0x801e5838), the 96 spark records (0x24 bytes at 0x801e5844: +0 alive, +1 phase, +2 age, +4 index, +6 size, +8 angle,
 * +0xc position, +0x18 velocity), the cue wait (0x801e69b4) and game_ticks. For every frame whose state changed the test
 * loads it into the script, runs one frame and compares; a frame that lights a tile also spawns sparks, which the engine
 * draws from its own rand() stream without the overlay's on-screen test, so those frames compare the flags and the queue
 * only. A bounce's random words (vx, vz, angle) are free: a spark that bounced in the frame took them from the shared rand()
 * after other stage code's draws (the floor's, between the wall update and the sparks in 0x801e3604), which the engine's
 * own stream cannot line up. Freedom searched on a miss: up to 32 rand draws before the wall's.
 *
 * Capture: proprietary/re/heat/dump.bin (or BUST_HEAT_CAPTURE); the stage mesh from the disc.
 */
#include "../src/model/stage.h"
#include "stage_script_util.h"
#include "testutil.h"

enum { BLK = 3744 };
#define LIT(m) ((m) + 16)
#define CTL(m) ((m) + 16 + 0x100)
#define SPK(m, k) ((m) + 16 + 0x108 + 0x24 * (k))
#define CUE(m) ((m) + 16 + 0x108 + 0xd80)

/* Load a block into the state (H_load), compare the state against a block (H_same: flags, queue and, unless `lights`, the
 * sparks with a bounce's words free). */
static char const HELPERS[] =
	"function H_load(s, b)\n"
	"  for w = 0, 1 do for p = 0, 7 do for t = 0, 15 do s.lit[w][p][t] = b.lit[w * 128 + p * 16 + t + 1] ~= 0 end end end\n"
	"  s.lit_any, s.pending, s.spark_next, s.cue_wait = b.lit_any ~= 0, b.pending, b.next, b.cue\n"
	"  for k = 0, 95 do local r = b.sparks[k + 1]\n"
	"    s.spark[k] = { alive = r[1] ~= 0, phase = r[2], age = r[3], idx = r[4], size = r[5], angle = r[6], pos = { r[7], r[8], r[9] },\n"
	"      vel = { r[10], r[11], r[12] } } end\n"
	"end\n"
	"function H_same(s, want, before, lights)\n"
	"  for w = 0, 1 do for p = 0, 7 do for t = 0, 15 do if s.lit[w][p][t] ~= (want.lit[w * 128 + p * 16 + t + 1] ~= 0) then return false end end end end\n"
	"  if s.pending ~= want.pending or s.lit_any ~= (want.lit_any ~= 0) then return false end\n"
	"  if lights then return true end\n"
	"  for k = 0, 95 do local x, y, b0 = s.spark[k], want.sparks[k + 1], before.sparks[k + 1]\n"
	"    local yal = y[1] ~= 0\n"
	"    if x.alive or yal then\n"
	"      local bounce = b0[1] ~= 0 and b0[2] == 0 and y[2] == 1\n"
	"      if x.alive ~= yal or x.phase ~= y[2] or x.age ~= y[3] or x.idx ~= y[4] or x.size ~= y[5] or (not bounce and x.angle ~= y[6]) then return false end\n"
	"      for c = 1, 3 do if x.pos[c] ~= y[6 + c] or ((not bounce or c == 2) and x.vel[c] ~= y[9 + c]) then return false end end\n"
	"    end end\n"
	"  return true\n"
	"end\n";

/* A block as a Lua table constructor. */
static int block_lua(u8 const *const m, char *const out, int const size)
{
	int n = snprintf(out, (size_t)size, "{ lit = {");
	for (int i = 0; i < 0x100; i++) {
		n += snprintf(out + n, (size_t)(size - n), "%d,", LIT(m)[i]);
	}
	n += snprintf(out + n, (size_t)(size - n), "}, lit_any = %d, pending = %d, next = %d, cue = %d, sparks = {", CTL(m)[0], CTL(m)[1],
		(int)rd32(CTL(m) + 4), (int)(s32)rd32(CUE(m)));
	for (int k = 0; k < 96; k++) {
		u8 const *const r = SPK(m, k);
		n += snprintf(out + n, (size_t)(size - n), "{%d,%d,%d,%d,%d,%d", r[0], r[1], r[2], (u8)rd16(r + 4), (s16)rd16(r + 6), rd16(r + 8));
		for (int c = 0; c < 6; c++) {
			n += snprintf(out + n, (size_t)(size - n), ",%d", (int)(s32)rd32(r + 0xc + 4 * c));
		}
		n += snprintf(out + n, (size_t)(size - n), "},");
	}
	n += snprintf(out + n, (size_t)(size - n), "} }");
	return n;
}

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	char const *const env = getenv("BUST_HEAT_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/heat/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HEAT", "stages.video_wall")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_archive *const ar = a ? bust_assets_archive(a, "STAGEE/ST_HEAT.DFS") : NULL;
	if (!ar) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	static bust_stage st;
	if (!bust_stage_load(&st, ar)) {
		printf("FAIL: HEAT loads\n"); return 1;
	}
	/* the wall from node 4's vertices, as the script's init takes them */
	bust_mesh const *const m = &st.mesh;
	static char src[64 * 1024];
	int n = snprintf(src, sizeof src, "%s\nlocal d = {", HELPERS);
	u8 const *const nd = m->data + m->nodes[4].state_off;
	for (u32 i = 0; i < rd32(nd + 8); i++) {
		u8 const *const v = nd + 0x0c + 8 * i;
		n += snprintf(src + n, sizeof src - (size_t)n, "{%d,%d,%d},", (s16)rd16(v), (s16)rd16(v + 2), (s16)rd16(v + 4));
	}
	snprintf(src + n, sizeof src - (size_t)n, "} T.M.build(T.self, d) return T.self.on");
	if (!stage_script_do(src, 0)) {
		printf("FAIL: the wall builds\n"); return 1;
	}
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, spawn = 0, spawn_ok = 0, last_tier = -1;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		if (last_tier < 0) {
			last_tier = (int)rd32(m0 + 8);
		}
		int const tier = (int)rd32(m1 + 8);
		if (!memcmp(m0 + 16, m1 + 16, 0x108 + 0xd80 + 4)) {
			if (tier != last_tier) {
				last_tier = tier;
			}
			continue;
		}
		int k = snprintf(src, sizeof src, "B0 = ");
		k += block_lua(m0, src + k, (int)sizeof src - k);
		k += snprintf(src + k, sizeof src - (size_t)k, " B1 = ");
		k += block_lua(m1, src + k, (int)sizeof src - k);
		snprintf(src + k, sizeof src - (size_t)k, " return 0");
		stage_script_do(src, 0);
		bool lights = memcmp(LIT(m0), LIT(m1), 0x100) != 0, done = false;
		for (int extra = 0; extra <= 32; extra++) {
			if (done) {
				break;
			}
			char run[400];
			snprintf(run, sizeof run, "local s = T.self; H_load(s, B0); s.tier_prev = %d; s.rng:set(%u); for _ = 1, %d do s.rng:next() end; "
				"T.M.frame(s, { tier = %d, tick = %u }, 2); return H_same(s, B1, B0, %s)", last_tier, rd32(m0 + 4), extra, tier,
				rd32(m1 + 16 + 0x108 + 0xd80 + 4), lights ? "true" : "false");
			done = stage_script_do(run, 0) != 0;
		}
		last_tier = tier;
		if (lights) {
			spawn++;
			if (done) {
				spawn_ok++;
			}
			continue;
		}
		steps++;
		if (done) {
			ok++;
		} else if (steps - ok <= 8) {
			printf("  frame %u differs\n", rd32(m0));
		}
	}
	printf("wall: %d of %d changed frames step (the sparks' physics, a bounce's random words free); %d of %d tile-lighting frames (flags and queue)\n", ok, steps, spawn_ok, spawn);
	blob_free(&d);
	if (ok != steps || spawn_ok != spawn) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
