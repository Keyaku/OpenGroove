/* test_light_replay.c — the stages' light animation (model/light: light_anim_update, the overlays' retargets) against
 * per-frame captures of the real game.
 *
 * tools/trace/battle_dump.lua with BD_REGIONS="0x80069180:0x280,stage+20:48,p1+4400:48,p2+4400:48" writes per battle frame
 * a 16-byte header (frame, rand seed, score tier, frame_dt), the light state arrays 0x80069180..0x80069400 (targets,
 * intervals, cursors and current values of lights 0..2), light 0's published block (stage context + 0x20) and the two
 * dancers' (CharStruct + 0x4400): direction matrix, colour matrix, back colour; then 0x80068498:4 (the song's beat counter,
 * KAPO's trigger) and 8 bytes of the stage's own state: FRIE 0x801e5cf0:4 and 0x801e4b84:4 (the prop word and its copy),
 * KERY 0x801e3aa0:8 (the spin's angle at +2, its rate at +4), HEAT 0x801e5834:8 (the flicker counter at +2), the others
 * 0x801e5cf0:8 (unused). For every frame whose state changed, the
 * test loads the arrays into bust_light_anim, runs one frame with the next frame's tier (a retarget fires when it differs
 * from the tier at the last changed frame) and compares the three published blocks.
 *
 * Captures: proprietary/re/lights/<CODE>.bin (or the directory BUST_LIGHT_CAPTURES); game data, skipped without them.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/model/light.h"
#include "../src/script/content.h"
#include "../src/script/stage_script.h"
#include "stage_script_util.h"
#include "testutil.h"
enum {
	BLK = 16 + 0x280 + 0x48 * 3 + 12,
	TAIL = 16 + 0x280 + 0x48 * 3,   /* u32 the song's beat counter (0x80068498), then 8 bytes of the stage's own words */
};
#define A(m, a) ((m) + 16 + ((a) - 0x80069180u))
static int eng(int const light) { return light == 0 ? 2 : light - 1; }
static void load(u8 const *const m, bust_light_anim *a)
{
	for (int l = 0; l < 3; l++) {
		int const e = eng(l);
		u8 const *p;
		p = A(m, 0x80069370u + 4u * l); memcpy(a->cur[e].bk, p, 3);
		p = A(m, 0x80069288u + 4u * l); memcpy(a->tgt[e].bk, p, 3);
		for (int j = 0; j < 9; j++) {
			a->cur[e].lcm[j] = (s16)rd16(A(m, 0x800692f0u + 0x20u * l + 2u * j));
			a->tgt[e].lcm[j] = (s16)rd16(A(m, 0x80069208u + 0x20u * l + 2u * j));
		}
		for (int j = 0; j < 3; j++) {
			a->cur[e].e0[j] = (s16)rd16(A(m, 0x800692a8u + 0x18u * l + 2u * j));
			a->cur[e].e2[j] = (s16)rd16(A(m, 0x800692a8u + 0x18u * l + 16u + 2u * j));
			a->tgt[e].e0[j] = (s16)rd16(A(m, 0x800691c0u + 0x18u * l + 2u * j));
			a->tgt[e].e2[j] = (s16)rd16(A(m, 0x800691c0u + 0x18u * l + 16u + 2u * j));
		}
		a->int_eul[e] = (s32)rd32(A(m, 0x80069268u + 4u * l)); a->int_mat[e] = (s32)rd32(A(m, 0x80069278u + 4u * l)); a->int_col[e] = (s32)rd32(A(m, 0x80069298u + 4u * l));
		a->cur_eul[e] = (s32)rd32(A(m, 0x80069350u + 4u * l)); a->cur_mat[e] = (s32)rd32(A(m, 0x80069360u + 4u * l)); a->cur_col[e] = (s32)rd32(A(m, 0x80069380u + 4u * l));
	}
}
static int cmpblk(bust_light const *const l, u8 const *const b, char *why, char const *const name)
{
	int bad = 0;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			if (l->dir[i][j] != (s16)rd16(b + 2 * (3 * i + j))) {
				bad |= 1;
			}
			if (l->lcm[i][j] != (s16)rd16(b + 0x20 + 2 * (3 * i + j))) {
				bad |= 2;
			}
		}
	}
	for (int k = 0; k < 3; k++) {
		if (l->bk[k] != b[0x40 + k]) {
			bad |= 4;
		}
	}
	if (bad) {
		sprintf(why + strlen(why), " %s%s%s%s", name, bad & 1 ? " dir" : "", bad & 2 ? " lcm" : "", bad & 4 ? " bk" : "");
		if (bad & 1) {
			sprintf(why + strlen(why), " (%d %d %d / %d %d %d)", l->dir[0][0], l->dir[0][1], l->dir[0][2], (s16)rd16(b), (s16)rd16(b + 2), (s16)rd16(b + 4));
		}
		if (bad & 2) {
			sprintf(why + strlen(why), " (%d %d %d / %d %d %d)", l->lcm[0][0], l->lcm[0][1], l->lcm[0][2], (s16)rd16(b + 0x20), (s16)rd16(b + 0x22), (s16)rd16(b + 0x24));
		}
		if (bad & 4) {
			sprintf(why + strlen(why), " (%d %d %d / %d %d %d)", l->bk[0], l->bk[1], l->bk[2], b[0x40], b[0x41], b[0x42]);
		}
	}
	return bad;
}
static int failures;

/* The light fields alone: the arrays from 0x800691c0, the blocks' matrices (not their translations) and back colours. */
static bool light_changed(u8 const *const m0, u8 const *m1)
{
	if (memcmp(A(m0, 0x800691c0u), A(m1, 0x800691c0u), 0x80069390u - 0x800691c0u)) {
		return true;
	}
	for (int k = 0; k < 3; k++) {
		u8 const *const b0 = m0 + 16 + 0x280 + 0x48 * k, *const b1 = m1 + 16 + 0x280 + 0x48 * k;
		if (memcmp(b0, b1, 18) || memcmp(b0 + 0x20, b1 + 0x20, 18) || memcmp(b0 + 0x40, b1 + 0x40, 3)) {
			return true;
		}
	}
	return false;
}

static void check_stage(char const *const code, char const *const path, int const allow)
{
	blob b;
	if (!blob_read_file(&b, path)) {
		printf("no capture %s; skipped\n", path); return;
	}
	u8 const *const d = b.data;
	int frames = (int)(b.size / BLK), ok = 0, tot = 0, last_tier = (int)rd32(d + 8);
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d + (size_t)i * BLK, *m1 = m0 + BLK;
		if (!light_changed(m0, m1)) {
			continue;
		}
		bool installed = false;
		for (u32 o = 0x800691c0u; o < 0x80069390u; o++) {
			if (installed) {
				break;
			}
			installed = *A(m0, o) != 0;
		}
		if (!installed) {
			continue;   /* scene_lights_set has not run yet */
		}
		bust_light_anim a; bust_light out[2];
		bust_light_anim_init(&a, code);
		load(m0, &a);
		a.tier_prev = last_tier;
		u8 const *const t0 = m0 + TAIL, *const t1 = m1 + TAIL;
		if (!strcmp(code, "KERY")) {   /* the spin is a stage script (scripts/stages/light_spin.lua), before the lights' frame */
			char src[200];
			snprintf(src, sizeof src, "T.self.angle, T.self.rate, T.self.nodes = %u, %u, {} T.M.before_lights(T.self, { tier = %d, dt = %d }) return 0",
				rd16(t0 + 6), rd16(t0 + 8), (int)rd32(m1 + 8), (int)(s32)rd32(m1 + 12));
			bust_stage_script_bind_lights(&a);
			stage_script_do(src, 0);
			bust_stage_script_bind_lights(NULL);
		}
		if (!strcmp(code, "HEAT")) {
			a.heat_count = t0[6];
		}
		if (!strcmp(code, "FRIE")) {
			a.prop_prev = rd32(t0 + 8) != 0; bust_light_anim_prop(&a, rd32(t1 + 4) != 0);
		}
		int const tier = (int)rd32(m1 + 8);
		bust_light_anim_frame(&a, tier, (s32)rd32(t1), (s32)rd32(m1 + 12), out);
		last_tier = tier;
		if (!strcmp(code, "PINK")) {
			/* ST_PINK 0x801e3308 (main.c): while its bit is set, column 1 of both dancers' colour matrices is a constant */
			static s16 const col[3] = { 0x2f00, 0x2400, 0x2a00 };
			u8 const *const block = m1 + 16 + 0x280 + 0x48;
			if ((s16)rd16(block + 0x22) == col[0] && (s16)rd16(block + 0x28) == col[1] && (s16)rd16(block + 0x2e) == col[2]) {
				for (int side = 0; side < 2; side++) {
					for (int k = 0; k < 3; k++) {
						out[side].lcm[k][1] = col[k];
					}
				}
			}
		}
		char why[1024] = "";
		int bad = cmpblk(&out[0], m1 + 16 + 0x280 + 0x48, why, "p1") | cmpblk(&out[1], m1 + 16 + 0x280 + 0x90, why, "p2") | cmpblk(&a.l0, m1 + 16 + 0x280, why, "l0");
		tot++;
		if (!bad) {
			ok++;
		} else if (tot - ok <= 10) {
			printf("  %s battle frame %u, tier %d -> %d:%s\n", code, rd32(m0), (int)rd32(m0 + 8), tier, why);
		}
	}
	printf("%s: %d of %d changed frames replay\n", code, ok, tot);
	if (tot - ok > allow) {
		printf("FAIL: %s: %d frames differ (at most %d expected)\n", code, tot - ok, allow); failures++;
	}
	blob_free(&b);
}

int main(int const argc, char **const argv)
{
	bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!ca || !bust_content_ensure_default(ca)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	if (!stage_script_load(argc > 1 ? argv[1] : ".", "KERY", "stages.light_spin")) {
		printf("FAIL: KERY's light spin script\n"); return 1;
	}
	char root[1024], dir[1100];
	char const *const env = getenv("BUST_LIGHT_CAPTURES");
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/lights", root);
	} else {
		printf("no captures; skipped\nOK\n"); return 0;
	}
	static struct { char const *code; int allow; } const stages[] = {
		{ "FRIE", 0 }, { "STRI", 0 }, { "KERY", 0 }, { "HEAT", 0 }, { "SYOW", 0 }, { "PINK", 0 }, { "KITY", 0 }, { "KAPO", 0 },
	};
	for (size_t i = 0; i < sizeof stages / sizeof stages[0]; i++) {
		char p[1200];
		snprintf(p, sizeof p, "%s/%s.bin", dir, stages[i].code);
		check_stage(stages[i].code, p, stages[i].allow);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
