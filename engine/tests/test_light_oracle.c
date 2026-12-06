/* test_light_oracle.c — the dancer's per-node light matrix against the frozen battle RAM (BUST_BATTLE_RAM).
 *
 * The RAM holds, for the P1 dancer (FRIE, clip 60 keyframe 13), the scene's direction matrix L (the dancer block + 0x4400) and each
 * node's light matrix at node + 0x4c. This checks LLM_n = (L x R_n) >> 12 with R_n built from the engine's pose, two ways: the product of the
 * pure local rotations down the hierarchy, and the node's accumulated matrix with its columns normalised.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/model/light.h"
#include "../src/model/model.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u8 *ram;
static s16 rs16(u32 a) { u32 const o = a & 0x1fffff; return (s16)(ram[o] | (ram[o + 1] << 8)); }

static void matmul(f32 const A[3][3], f32 const B[3][3], f32 C[3][3])
{
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			f32 s = 0;
			for (int k = 0; k < 3; k++) {
				s += A[i][k] * B[k][j];
			}
			C[i][j] = s;
		}
	}
}

/* NCDS outputs sampled on the real game (pcsx-redux, HIRO stage; tools/trace/light_probe.lua): the GTE held LLM =
 * [2867 2867 0; -2867 -2867 0; 0 -4096 0], LCM = [2048 3856 4761; 2048 4608 0; 1536 6336 0], BK = 128 and base 0x7f7f7f. */
static void test_arithmetic(void)
{
	bust_light l;
	memset(&l, 0, sizeof(l));
	s16 const llm[3][3] = { { 2867, 2867, 0 }, { -2867, -2867, 0 }, { 0, -4096, 0 } };
	s16 const lcm[3][3] = { { 2048, 3856, 4761 }, { 2048, 4608, 0 }, { 1536, 6336, 0 } };
	memcpy(l.lcm, lcm, sizeof(lcm));
	l.bk[0] = l.bk[1] = l.bk[2] = 128;
	u8 const base[3] = { 0x7f, 0x7f, 0x7f };
	static struct { s32 n[3]; u8 rgb[3]; } const cases[] = {
		{ { 4096, 0, 0 }, { 107, 107, 96 } },        /* NCDT V0 -> RGB0 0x606b6b */
		{ { 2896, 0, -2896 }, { 94, 94, 87 } },      /* V1 -> 0x575e5e */
		{ { 0, 0, 0 }, { 63, 63, 63 } },             /* back colour only */
		{ { 0, 0, -4096 }, { 63, 63, 63 } },
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		u8 out[3];
		bust_light_ncd(llm, &l, cases[i].n[0], cases[i].n[1], cases[i].n[2], base, out);
		CHECK(out[0] == cases[i].rgb[0] && out[1] == cases[i].rgb[1] && out[2] == cases[i].rgb[2],
			"NCDS case %u: %d %d %d, the real GTE gave %d %d %d", i, out[0], out[1], out[2], cases[i].rgb[0], cases[i].rgb[1], cases[i].rgb[2]);
	}
}

int main(int const argc, char **const argv)
{
	{
		/* the dancers' node maps are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	test_arithmetic();
	char const *const disc = argc > 1 ? argv[1] : ".";
	char const *const ramp = getenv("BUST_BATTLE_RAM");
	if (!ramp) {
		printf("skip: BUST_BATTLE_RAM not set\n"); return 0;
	}
	FILE *const f = fopen(ramp, "rb");
	if (!f) {
		printf("skip: no RAM file\n"); return 0;
	}
	ram = calloc(1, 0x200000);
	size_t const got = fread(ram, 1, 0x200000, f);
	fclose(f);
	(void)got;

	bust_assets *a = bust_assets_open(disc);
	if (!a) {
		printf("no disc\n"); return 1;
	}
	size_t sz = 0;
	u8 const *cd = bust_assets_file(a, "PLAYER2/P_FRIEA2.DFS", &sz);
	if (!cd) {
		printf("no character\n"); return 1;
	}
	dfs_archive ar;
	if (!dfs_open(&ar, cd, sz)) {
		printf("dfs_open failed\n"); return 1;
	}
	u32 e0s = 0, e1s = 0;
	u8 const *e0 = dfs_entry_data(&ar, 0, &e0s), *e1 = dfs_entry_data(&ar, 1, &e1s);
	bust_scene s;
	bust_scene_init(&s);
	bust_actor *const act = &s.actors[0];
	bust_mesh_load(&act->mesh, e0, e0s);
	bust_anim_load(&act->anim, e1, e1s);
	act->node_map = bust_char_node_map("FRIE", &act->node_map_count);
	s.actor_count = 1;
	bust_actor_apply_clip(act, 60, 13);

	u32 const blk = 0x80134b54, wc = 0x80134b68;
	/* FRIE's light 1 from the stage table against the RAM's dancer block: direction (built from the eulers), colour matrix, back colour */
	bust_light fl;
	CHECK(bust_light_for_stage("FRIE", 0, &fl), "no FRIE light");
	int derr = 0;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			int const e = abs(fl.dir[i][j] - rs16(blk + 0x4400 + 2 * (3 * i + j)));
			if (e > derr) {
				derr = e;
			}
			CHECK(fl.lcm[i][j] == rs16(blk + 0x4420 + 2 * (3 * i + j)), "FRIE colour matrix [%d][%d]", i, j);
		}
	}
	for (int i = 0; i < 3; i++) {
		CHECK(fl.bk[i] == ram[(blk + 0x4440 + (u32)i) & 0x1fffff], "FRIE back colour %d: %d", i, fl.bk[i]);
	}
	printf("FRIE direction matrix: max difference from the RAM %d (of 4096)\n", derr);
	CHECK(derr <= 4, "FRIE direction matrix differs from the RAM by %d", derr);
	f32 L[3][3];
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			L[i][j] = (f32)fl.dir[i][j] / 4096.0f;
		}
	}

	int const nn = act->mesh.node_count;
	f32 (*Rw)[3][3] = calloc((size_t)nn, sizeof(*Rw));
	int worst_a = 0, worst_b = 0;
	for (int n = 0; n < nn && n < 21; n++) {
		int const par = act->mesh.nodes[n].parent;
		f32 Rl[3][3];
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				Rl[i][j] = act->rot_out[n].m[i][j];
			}
		}
		if (par >= 0 && par < nn) {
			matmul(Rw[par], Rl, Rw[n]);
		} else {
			memcpy(Rw[n], Rl, sizeof(Rl));
		}
		/* variant B: the accumulated pose matrix, columns normalised */
		f32 Rb[3][3];
		for (int j = 0; j < 3; j++) {
			f32 const len = sqrtf(act->pose[n].m[0][j] * act->pose[n].m[0][j] + act->pose[n].m[1][j] * act->pose[n].m[1][j] + act->pose[n].m[2][j] * act->pose[n].m[2][j]);
			for (int i = 0; i < 3; i++) {
				Rb[i][j] = len > 0 ? act->pose[n].m[i][j] / len : (i == j);
			}
		}
		f32 LA[3][3], LB[3][3];
		matmul(L, Rw[n], LA);
		matmul(L, Rb, LB);
		int ea = 0, eb = 0;
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				int const ram_v = rs16(wc + (u32)n * 0x100 + 0x4c + 2 * (3 * i + j));
				int const da = abs((int)lroundf(LA[i][j] * 4096.0f) - ram_v), db = abs((int)lroundf(LB[i][j] * 4096.0f) - ram_v);
				if (da > ea) {
					ea = da;
				}
				if (db > eb) {
					eb = db;
				}
			}
		}
		if (getenv("LIGHT_VERBOSE")) {
			printf("node %2d: pure-rotation chain max err %4d, normalised pose max err %4d\n", n, ea, eb);
		}
		if (ea > worst_a) {
			worst_a = ea;
		}
		if (eb > worst_b) {
			worst_b = eb;
		}
	}
	printf("worst error over %d nodes (4096 = 1.0): pure-rotation chain %d, normalised pose %d\n", nn, worst_a, worst_b);
	CHECK(worst_a < 500, "the pure-rotation chain differs from the RAM's node light matrices by %d", worst_a);
	free(Rw);
	dfs_close(&ar);
	bust_scene_free(&s);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
