/* test_gas_replay.c — GAS's spinning spotlights (scripts/stages/spinning_spots.lua with GAS's parameters) against a
 * per-frame capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 9 with BD_RAM=600 and
 *   BD_REGIONS="0x801e55d8:0x4,p1+36f4:c,p1+4420:12,p2+36f4:c,p2+4420:12,q1+36f4:c,q1+4420:12,q2+36f4:c,q2+4420:12"
 * writes per battle frame the angle and speed (0x801e55d8 / da), and for the four dancer slots the root (A_POS) and the
 * colour matrix (+0x4420); ram.bin holds the light pools (the type-3 node 16's vertices, *(*(*(stage + 0xc) + 0x10dc) + 4)).
 * For every frame whose angle or speed changed the test runs one frame of the script and compares both words; on every
 * frame it checks each present dancer's column 0 (0x1800 lit, 0x800 not) against the script's pool test at the frame's
 * angle.
 *
 * Captures: proprietary/re/gas/{dump.bin, ram.bin} (or the directory BUST_GAS_CAPTURE); game data, skipped without them.
 */
#include "stage_script_util.h"
#include "testutil.h"

static int failures;

enum { BLK = 16 + 4 + 4 * 30 };
#define SLOT(m, k) ((m) + 20 + 30 * (k))

int main(int const argc, char **const argv)
{
	char root[1024], dir[1100], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "GAS", "stages.spinning_spots")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	char const *const env = getenv("BUST_GAS_CAPTURE");
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/gas", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d, r;
	snprintf(p, sizeof p, "%s/dump.bin", dir);
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	snprintf(p, sizeof p, "%s/ram.bin", dir);
	if (!blob_read_file(&r, p)) {
		printf("no %s; skipped\nOK\n", p); return 0;
	}
	#define R32(a) rd32(r.data + ((a) & 0x1fffffu))
	u32 const g = R32(R32(R32(0x80097a2cu) + 0xc) + 0x10dc), v = R32(g + 4);
	char src[800];
	int n = snprintf(src, sizeof src, "T.self.on = true; T.self.pools = {");
	for (int i = 0; i < 16; i++) {
		n += snprintf(src + n, sizeof src - (size_t)n, "{");
		for (int c = 0; c < 3; c++) {
			n += snprintf(src + n, sizeof src - (size_t)n, "%d,", (s16)rd16(r.data + ((v + 8u * (u32)i + 2u * (u32)c) & 0x1fffffu)));
		}
		n += snprintf(src + n, sizeof src - (size_t)n, "},");
	}
	snprintf(src + n, sizeof src - (size_t)n, "} return 0");
	stage_script_do(src, 0);
	int frames = (int)(d.size / BLK), steps = 0, step_ok = 0, lit_n[2] = { 0, 0 }, lit_ok[2] = { 0, 0 }, lit_on = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		if (rd32(m0 + 16) != rd32(m1 + 16)) {
			char run[200];
			snprintf(run, sizeof run, "local s = T.self; s.speed, s.angle = %u, %u; T.M.frame(s, { tier = %d }, %d); return s.speed * 65536 + s.angle",
				rd16(m0 + 18), rd16(m0 + 16), (int)rd32(m1 + 8), (int)(s32)rd32(m1 + 12));
			s64 const got = stage_script_do(run, -1);
			steps++;
			if (got == (s64)rd16(m1 + 18) * 65536 + rd16(m1 + 16)) {
				step_ok++;
			} else if (steps - step_ok <= 8) {
				printf("  frame %u: %llx / %x\n", rd32(m0), (long long)got, rd16(m1 + 18) * 65536 + rd16(m1 + 16));
			}
		}
		char at[80];
		snprintf(at, sizeof at, "T.self.angle = %u return 0", rd16(m1 + 16));
		stage_script_do(at, 0);
		for (int k = 0; k < 4; k++) {
			u8 const *const s1 = SLOT(m1, k), *const s0 = SLOT(m0, k);
			s16 const c0 = (s16)rd16(s1 + 12);
			if (c0 != 0x1800 && c0 != 0x800) {
				continue;   /* no dancer in the slot, or not set yet */
			}
			if (rd16(s1 + 12 + 6) != (u16)c0 || rd16(s1 + 12 + 12) != (u16)c0) {
				continue;
			}
			for (int w = 0; w < 2; w++) {
				u8 const *const side_src = w ? s1 : s0;
				s32 const pos[3] = { (s32)rd32(side_src), (s32)rd32(side_src + 4), (s32)rd32(side_src + 8) };
				char q[160];
				snprintf(q, sizeof q, "return T.M.lit(T.self, { %d, %d, %d })", pos[0], pos[1], pos[2]);
				bool const lit = stage_script_do(q, 0) != 0;
				lit_n[w]++;
				if (lit == (c0 == 0x1800)) {
					lit_ok[w]++;
				}
			}
			lit_on += c0 == 0x1800;
		}
	}
	printf("speed / angle: %d of %d changed frames step\n", step_ok, steps);
	printf("lit: %d of %d with the previous frame's root, %d of %d with the frame's own (%d lit)\n", lit_ok[0], lit_n[0], lit_ok[1], lit_n[1], lit_on);
	if (step_ok != steps) {
		printf("FAIL: the speed / angle step\n"); failures++;
	}
	if (lit_ok[0] != lit_n[0] && lit_ok[1] != lit_n[1]) {
		printf("FAIL: the pool test\n"); failures++;
	}
	blob_free(&d);
	blob_free(&r);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
