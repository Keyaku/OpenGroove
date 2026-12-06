/* test_ham_replay.c — HAM's seven-piece stack (scripts/stages/piece_stack.lua with HAM's parameters) against a per-frame
 * capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 3, player 1's score held at tier 2 from battle frame 1000, with
 * BD_REGIONS="0x801e4704:0x140,0x801e4838:0xc,smat+0:20@20*8,sscl+0:80" writes per battle frame the pieces' records
 * (0x2c bytes at 0x801e4704 for piece i + 1: base scale +0x10, euler z +0x24, wobble phase +0x28), the state words (state
 * 0x801e4838, count 3a, current piece 3c, phase 3e, direction 40, s16 each), root slots 0..7's matrices and their scales
 * (16 bytes a slot). For every frame whose state changed at tier 2 the test runs one step of the script from the previous
 * frame's state and compares the words, the slots' translations and scales, and each slot's rotation with RotMatrix(0, 0,
 * ez). The rest translations are the slots' at the first frame.
 *
 * Capture: proprietary/re/ham/dump.bin (or BUST_HAM_CAPTURE); game data, skipped without it.
 */
#include "../src/util/math.h"
#include "stage_script_util.h"
#include "testutil.h"

enum { PIECES = 7 };

enum { BLK = 16 + 0x140 + 0xc + 0x100 + 0x80 };
#define REC(m, i) ((m) + 16 + 0x2c * (i))
#define ST(m, a) ((m) + 16 + 0x140 + ((a) - 0x801e4838u))
#define MAT(m, n) ((m) + 16 + 0x14c + 0x20 * (n))
#define SCL(m, n) ((m) + 16 + 0x24c + 0x10 * (n))

/* The block's state words, records and slots as Lua assignments to `s` (load) or a comparison with `s` (same). */
static int block(u8 const *const m, char *const out, int const size, bool const compare)
{
	char const *const op = compare ? " == " : " = ", *const sep = compare ? " and " : "; ";
	int n = snprintf(out, (size_t)size, compare ? "return " : "");
	n += snprintf(out + n, (size_t)(size - n), "s.state%s%d%ss.count%s%d%ss.cur%s%d%ss.phase%s%d%ss.dir%s%d", op, (s16)rd16(ST(m, 0x801e4838u)), sep,
		op, (s16)rd16(ST(m, 0x801e483au)), sep, op, (s16)rd16(ST(m, 0x801e483cu)), sep, op, (s16)rd16(ST(m, 0x801e483eu)), sep, op,
		(s16)rd16(ST(m, 0x801e4840u)));
	for (int i = 0; i < PIECES; i++) {
		for (int a = 0; a < 3; a++) {
			n += snprintf(out + n, (size_t)(size - n), "%ss.base_scale[%d][%d]%s%d", sep, i + 1, a + 1, op, (s32)rd32(REC(m, i) + 0x10 + 4 * a));
		}
		n += snprintf(out + n, (size_t)(size - n), "%ss.rec_ez[%d]%s%d%ss.rec_phase[%d]%s%d", sep, i + 1, op, (s16)rd16(REC(m, i) + 0x24), sep, i + 1,
			op, (s16)rd16(REC(m, i) + 0x28));
	}
	for (int k = 1; k <= PIECES; k++) {
		for (int a = 0; a < 3; a++) {
			n += snprintf(out + n, (size_t)(size - n), "%ss.t[%d][%d]%s%d%ss.scale[%d][%d]%s%d", sep, k, a + 1, op, (s32)rd32(MAT(m, k) + 0x14 + 4 * a),
				sep, k, a + 1, op, (s32)rd32(SCL(m, k) + 4 * a));
		}
	}
	return n;
}

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HAM", "stages.piece_stack")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	char const *const env = getenv("BUST_HAM_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/ham/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, rot_ok = 0, rots = 0;
	static char src[16384];
	int sn = snprintf(src, sizeof src, "local r = {");
	for (int n = 1; n <= PIECES; n++) {
		sn += snprintf(src + sn, sizeof src - (size_t)sn, "{%d,%d,%d},", (s32)rd32(MAT(d.data, n) + 0x14), (s32)rd32(MAT(d.data, n) + 0x18),
			(s32)rd32(MAT(d.data, n) + 0x1c));
	}
	snprintf(src + sn, sizeof src - (size_t)sn, "} T.M.build(T.self, r) return 0");
	stage_script_do(src, 0);
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1 || rd32(m1 + 8) != 2 || !memcmp(m0 + 16, m1 + 16, BLK - 16)) {
			continue;
		}
		int k = snprintf(src, sizeof src, "local s = T.self; ");
		k += block(m0, src + k, (int)sizeof src - k, false);
		snprintf(src + k, sizeof src - (size_t)k, "; T.M.step(s, %d) return 0", (int)(s32)rd32(m1 + 12));
		stage_script_do(src, 0);
		k = snprintf(src, sizeof src, "local s = T.self; ");
		block(m1, src + k, (int)sizeof src - k, true);
		bool const good = stage_script_do(src, 0) != 0;
		for (int n = 1; n <= PIECES; n++) {
			char q[60];
			snprintf(q, sizeof q, "return T.self.ez[%d]", n);
			s16 r[3] = { 0, 0, (s16)stage_script_do(q, 0) }, mm[3][3];
			bust_rot_matrix_gte(r, mm);
			bool same = true;
			for (int c = 0; c < 9; c++) {
				same = same && mm[c / 3][c % 3] == (s16)rd16(MAT(m1, n) + 2 * c);
			}
			rots++;
			rot_ok += same;
		}
		steps++;
		if (good) {
			ok++;
		} else if (steps - ok <= 8) {
			printf("  frame %u differs\n", rd32(m0));
		}
	}
	printf("stack: %d of %d changed frames step; the slots' rotations: %d of %d\n", ok, steps, rot_ok, rots);
	blob_free(&d);
	if (ok != steps || rot_ok != rots || !steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
