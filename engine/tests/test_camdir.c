/* test_camdir.c — the battle camera director (decomp a_800156c4_camera.c). The tables come from the EXE; the
 * duel camera at equal scores is the frozen battle RAM's camera (eye (0, 752, 4000), target (0, 752, 0)). */
#include <math.h>

#include "../src/game/camdir.h"
#include "../src/util/math.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A section of mode 1 ({eye, target} records): n records walking x from 0 by 100. */
static u8 sec_a[4 + 12 * 4], sec_b[4 + 12 * 3];
static void make_section(u8 *const s, int n, int const x0, int const dx)
{
	wr16(s, (u16)n);
	wr16(s + 2, 0x4000);   /* mode 1, H = 0 -> 0x180 */
	for (int i = 0; i < n; i++) {
		u8 *const r = s + 4 + 12 * i;
		wr16(r, (u16)(x0 + dx * i)); wr16(r + 2, 500); wr16(r + 4, 3000);
		wr16(r + 6, 0); wr16(r + 8, 500); wr16(r + 10, 0);
	}
}

static int rand_state;
static s32 test_rand(void *const u) { (void)u; return (rand_state = rand_state * 5 + 1) & 0x7fff; }
static u8 const *cut(void *const u, int i) { (void)u; (void)i; return sec_b; }
static u8 const *stagep(void *u, int i) { (void)u; (void)i; return sec_a; }

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	bust_exe exe;
	if (!as || !bust_exe_open(&exe, as)) {
		printf("no SCES_013.13; skipped\nOK\n"); return 0;
	}
	static bust_camdir c;
	CHECK(bust_camdir_load(&c, &exe), "the tables load");
	CHECK(c.sin_table[0] == 0 && c.sin_table[0x400] == 0x1000 && c.sin_table[0x400 + 0x400] == 0, "the sine table: sin 0 = 0, cos 0 = 0x1000 (%d %d)", c.sin_table[0], c.sin_table[0x400]);
	CHECK(c.neutral_eye[0] == 0 && c.neutral_eye[1] == 752 && c.neutral_eye[2] == 4000 && c.neutral_target[1] == 752 && c.neutral_target[2] == 0, "the neutral pose is (0,752,4000) -> (0,752,0)");
	CHECK(rd16(c.cut_rows[0]) > 0 && rd16(c.cut_rows[0]) <= 16, "cut row 0 has %d steps", rd16(c.cut_rows[0]));
	CHECK(c.tl_tab[0] == 93, "the timeline starts at 93 (%d)", c.tl_tab[0]);

	make_section(sec_a, 4, -400, 100);
	make_section(sec_b, 3, 1000, 50);
	bust_camdir_env env;
	memset(&env, 0, sizeof(env));
	env.dt = 2;
	env.stage_id = 2;
	env.rand = test_rand;
	env.cut_path = cut;
	env.stage_path = stagep;
	env.beat_t0 = 100; env.beat_t16 = 1100;
	env.dancer[0].kind = env.dancer[1].kind = 2;
	env.dancer[0].aim_y = env.dancer[1].aim_y = 782;
	env.dancer[0].cam_x = -784; env.dancer[1].cam_x = 784;
	env.dancer[0].root[0] = -855; env.dancer[0].root[1] = 765; env.dancer[0].root[2] = 295;
	env.dancer[1].root[0] = 713; env.dancer[1].root[1] = 765; env.dancer[1].root[2] = 295;

	/* camera_init plays the stage's intro path for 250 ticks (125 frames), then the director blends to the neutral pose
	 * for 30 ticks and starts the follow camera. */
	bust_camdir_start(&c, &env);
	CHECK(c.mode == BUST_CAM_PATH && c.intro == 0, "init starts the intro path");
	int frames = 0, saw_blend = 0;
	while (c.intro != 2 && frames < 1000) {
		bust_camdir_frame(&c, &env);
		if (c.mode == BUST_CAM_BLEND) {
			saw_blend = 1;
		}
		frames++;
	}
	CHECK(saw_blend && c.intro == 2 && c.mode == BUST_CAM_FOLLOW, "intro path, blend, follow (%d frames)", frames);
	CHECK(frames >= 125 && frames <= 125 + 16 + 2, "about 125 + 15 frames (%d)", frames);
	CHECK(c.eye[0] == 0 && c.eye[1] == 752 && c.eye[2] == 4000 && c.target[1] == 752 && c.target[2] == 0, "the blend ends on the neutral pose (%d %d %d)", c.eye[0], c.eye[1], c.eye[2]);

	/* The duel camera at equal scores holds the neutral pose: the frozen battle RAM's camera. */
	for (int i = 0; i < 200; i++) {
		bust_camdir_frame(&c, &env);
	}
	CHECK(c.mode == BUST_CAM_FOLLOW && c.eye[0] == 0 && c.eye[1] == 752 && c.eye[2] == 4000 && c.target[0] == 0 && c.target[1] == 752 && c.target[2] == 0,
		"equal scores: eye (0, 752, 4000), target (0, 752, 0): got (%d %d %d) (%d %d %d)", c.eye[0], c.eye[1], c.eye[2], c.target[0], c.target[1], c.target[2]);

	/* Player 1 ahead of player 0 by 0x800: the camera moves, mirrored by the sign, and settles on the segment's pose. */
	env.score[0] = 0; env.score[1] = 0x800;
	for (int i = 0; i < 100; i++) {
		bust_camdir_frame(&c, &env);
	}
	s32 const ex = c.eye[0], tx = c.target[0];
	CHECK(ex != 0 && c.eye[2] != 4000, "a score lead moves the camera (eye %d %d %d)", c.eye[0], c.eye[1], c.eye[2]);
	CHECK(c.eye[0] - c.def_eye[0] >= -8 && c.eye[0] - c.def_eye[0] <= 8, "it settles on the pose (1/8 easing): %d vs %d", c.eye[0], c.def_eye[0]);
	env.score[0] = 0x800; env.score[1] = 0;
	for (int i = 0; i < 200; i++) {
		bust_camdir_frame(&c, &env);
	}
	CHECK(c.eye[0] > 0 && ex < 0 ? true : (c.eye[0] * ex < 0), "the other lead mirrors x (%d vs %d)", c.eye[0], ex);
	(void)tx;

	/* A wind-up or attack bit snaps the pose back to the neutral. */
	env.flags[0] = 0x88;
	for (int i = 0; i < 200; i++) {
		bust_camdir_frame(&c, &env);
	}
	CHECK(c.eye[0] >= -8 && c.eye[0] <= 8 && c.eye[1] >= 744 && c.eye[1] <= 760 && c.eye[2] >= 3992 && c.eye[2] <= 4008, "wind-up: back to the neutral pose within the integer easing's 1/8 stall (%d %d %d)", c.eye[0], c.eye[1], c.eye[2]);
	env.flags[0] = 0; env.score[0] = env.score[1] = 0;

	/* The turn level changes (gate bits 2-3): a cut for the turn player, for beat_t16 - beat_t0 ticks. */
	env.beat_gate = 1 << 2;
	bust_camdir_frame(&c, &env);
	CHECK(c.mode == BUST_CAM_PATH && c.section == sec_b, "level 1: a cut path starts");
	CHECK(c.rate == (3 << 12) / 1000, "rate = (count << 12) / duration (%d)", c.rate);
	int n = 0;
	while (c.mode == BUST_CAM_PATH && n < 2000) {
		env.beat_gate = 1 << 2; bust_camdir_frame(&c, &env); n++;
	}
	CHECK(c.mode == BUST_CAM_IDLE, "the cut ends after its duration (%d frames, mode %d)", n, c.mode);
	CHECK(n >= 400 && n <= 520, "about 1000 ticks / 2 = 500 frames (%d)", n);
	env.beat_gate = 0;
	bust_camdir_frame(&c, &env);
	CHECK(c.mode == BUST_CAM_FOLLOW, "level 0: the follow camera again");

	/* The result shot: gate 0x100 rising, player 0 ahead -> a path for duration -0x800. */
	env.flags[0] = 0x200;
	env.beat_gate = 0x100;
	bust_camdir_frame(&c, &env);
	CHECK(c.mode == BUST_CAM_PATH && c.who == 0, "the winner's shot (who %d)", c.who);
	CHECK(c.rate == (-0x800 * -6) / 5, "negative duration: rate = duration * -6 / 5 (%d)", c.rate);

	/* Nobody ahead: the saved pose is restored. */
	env.beat_gate = 0; bust_camdir_frame(&c, &env);
	env.flags[0] = 0;
	env.beat_gate = 0x100;
	bust_camdir_frame(&c, &env);
	CHECK(c.who == -1 && (c.mode == BUST_CAM_FOLLOW || c.mode == BUST_CAM_IDLE), "nobody ahead: reset (mode %d)", c.mode);

	/* Presentations (scene kind 3 / 4) take no beat-driven cuts. */
	bust_camdir_start(&c, &env);
	env.scene_kind = 3;
	env.beat_gate = 1 << 2;
	for (int i = 0; i < 400; i++) {
		bust_camdir_frame(&c, &env);
	}
	CHECK(c.mode != BUST_CAM_PATH || c.section == NULL || c.intro < 2, "a presentation ignores the turn cuts");

	/* VectorNormalS (0x8004a740): the port against a direct emulation of the disassembly, reading the table
	 * (192 s16 at 0x8005c76c) from the EXE. */
	{
		s16 tab[192];
		int tab_ok = 1;
		for (int i = 0; i < 192; i++) {
			tab[i] = bust_exe_s16(&exe, 0x8005c76cu + 2u * (u32)i);
		}
		static s16 const vecs[][3] = {
			{ 0, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 1, 1, 1 }, { 3, 4, 0 }, { 0, 752, -4000 },
			{ 100, 200, 300 }, { -1234, 567, 8901 }, { 32767, 0, 0 }, { -32768, 0, 0 }, { 20000, 20000, 20000 },
			{ (s16)46340, 0, 0 }, { 2, 3, 5 }, { -7, 9, -11 }, { 4000, -752, 0 }, { 12345, -23456, 5 },
		};
		int const nv = (int)(sizeof(vecs) / sizeof(vecs[0]));
		u32 rs = 12345;
		for (int k = 0; k < nv + 20000; k++) {
			s16 in[3];
			if (k < nv) {
				in[0] = vecs[k][0]; in[1] = vecs[k][1]; in[2] = vecs[k][2];
			} else {
				/* a mix of magnitudes */
				int const bits = 1 + (k % 16);
				for (int i = 0; i < 3; i++) {
					rs = rs * 1103515245u + 12345u;
					in[i] = (s16)((s32)((rs >> 8) & ((1u << bits) - 1)) - (1 << (bits - 1)));
				}
			}
			/* the steps: SQR, sum, LZCR, shift, table, GPF, shift */
			u32 sum = 0;
			for (int i = 0; i < 3; i++) {
				sum += (u32)((s32)in[i] * in[i]);
			}
			s32 const v0 = (s32)sum;
			/* a sum of 2^31 or more indexes before the EXE's table (not ported) */
			if (v0 < 0) {
				continue;
			}
			int const lzcr = v0 == 0 ? 32 : __builtin_clz((u32)v0);
			int const v1 = lzcr & ~1;
			int const t6 = (31 - v1) >> 1;
			int const t3 = v1 - 24;
			s32 t4 = t3 < 0 ? (v0 >> -t3) : (s32)((u32)v0 << t3);
			t4 -= 0x40;
			s32 const ir0 = (t4 >= 0 && t4 < 192) ? tab[t4] : 0;
			s16 ref[3], got[3];
			for (int i = 0; i < 3; i++) {
				ref[i] = (s16)(((s32)in[i] * ir0) >> (t6 & 31));
			}
			bust_vector_normal_s(in, got);
			if (got[0] != ref[0] || got[1] != ref[1] || got[2] != ref[2]) {
				CHECK(0, "VectorNormalS (%d %d %d): port %d %d %d, emulation %d %d %d", in[0], in[1], in[2], got[0], got[1], got[2], ref[0], ref[1], ref[2]);
				break;
			}
			if (k < nv) {
				double const l = sqrt((double)in[0] * in[0] + (double)in[1] * in[1] + (double)in[2] * in[2]);
				s16 old[3];
				for (int i = 0; i < 3; i++) {
					old[i] = l > 0 ? (s16)(in[i] * 4096.0 / l) : 0;
				}
				printf("  normal (%6d %6d %6d) -> hw %5d %5d %5d, old double %5d %5d %5d\n", in[0], in[1], in[2], got[0], got[1], got[2], old[0], old[1], old[2]);
			}
		}
		/* the table is the formula's: floor(4096 * sqrt(64 / (64 + i))) */
		for (int i = 0; i < 192; i++) {
			s32 t = 4096;
			while ((s64)t * t * (64 + i) > (1LL << 30)) {
				t--;
			}
			if (t != tab[i]) {
				tab_ok = 0;
			}
		}
		CHECK(tab_ok, "the table is the formula");
		s16 z[3] = { 0, 0, 0 }, o[3] = { 9, 9, 9 };
		bust_vector_normal_s(z, o);
		CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0, "the zero vector stays zero");
		s16 u[3] = { 0, 0, 4096 };
		bust_vector_normal_s(u, o);
		CHECK(o[0] == 0 && o[1] == 0 && o[2] == 4096, "an axis vector is 4096 (%d)", o[2]);
	}

	bust_assets_close(as);
	if (failures) {
		printf("FAILURES\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
