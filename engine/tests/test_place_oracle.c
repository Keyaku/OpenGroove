/* test_place_oracle.c — the dancers' placement against the real game, frame by frame (.claude/docs/mechanics/Placement.md "The game
 * frame and the clip clock"): proprietary/re/place_kapo (FRIE vs KAPO on KAPO's stage, battle_dump.lua: per battle frame
 * both dancers' A_POS +0x36f4, play context +0x3714, A_XFORM_T +0x439c, home +0x43c8, +0x43e8), or $BUST_PLACE_DUMP and
 * $BUST_PLACE_STAGE. The two runs are aligned on player 2's first clip change; the CPU's random moves part them later, so
 * the comparison runs to BUST_PLACE_TICKS (default 400) ticks after it. Prints the error by window; skipped without the dump. */
#include <math.h>

#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { REC = 16 + 112, MAXF = 8000 };
typedef struct { s32 pos[2][3], xf[2][3]; u16 clip[2]; f32 drawn[2][3]; } frame_t;

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	char root[1024], path[1200];
	char const *dp = getenv("BUST_PLACE_DUMP");
	if (!dp || !*dp) {
		if (!bust_test_repo_root(".", root, sizeof root)) {
			printf("no dump; skipped\nOK\n"); return 0;
		}
		snprintf(path, sizeof path, "%s/proprietary/re/place_kapo/dump.bin", root);
		dp = path;
	}
	FILE *const f = fopen(dp, "rb");
	if (!f) {
		printf("no dump; skipped\nOK\n"); return 0;
	}
	static u8 buf[REC * MAXF];
	size_t const n = fread(buf, 1, sizeof buf, f) / REC;
	fclose(f);
	static frame_t real[MAXF];
	for (size_t i = 0; i < n; i++) {
		u8 const *o = buf + i * REC + 16;
		for (int p = 0; p < 2; p++, o += 56) {
			for (int k = 0; k < 3; k++) {
				real[i].pos[p][k] = (s32)rd32(o + 4 * k); real[i].xf[p][k] = (s32)rd32(o + 24 + 4 * k);
			}
			real[i].clip[p] = rd16(o + 12 + 4);
		}
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	char const *const sc = getenv("BUST_PLACE_STAGE");
	int const stage = bust_chart_stage_of(sc && *sc ? sc : "KAPO");
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	bust_battle_start(&b, as, 7, bust_roster_id("FRIE"), 1, stage);
	bust_scene_init(&scn);
	bust_setup_init(&s, as, r, &scn);
	bust_setup_load_round(&s, &b);
	static frame_t eng[MAXF];
	int en = 0;
	for (; en < MAXF && en < 3000; en++) {
		bust_battle_tick(&b);
		bust_setup_pose_dancers(&s, &b);
		for (int p = 0; p < 2; p++) {
			for (int k = 0; k < 3; k++) {
				eng[en].pos[p][k] = b.dancer[p].pos[k]; eng[en].xf[p][k] = b.dancer[p].xform_t[k];
			}
			eng[en].clip[p] = (u16)b.dancer[p].clip;
			/* where the body is drawn: the placement times node 0's world (the original draws it at A_POS) */
			mat4 w = mat_mul(bust_scene_placement(&scn, p), scn.actors[p].pose[0]);
			for (int k = 0; k < 3; k++) {
				eng[en].drawn[p][k] = w.m[k][3];
			}
		}
	}
	/* align: the first clip change of player 2 after its first clip */
	int fr = -1, te = -1;
	for (size_t i = 1; i < n; i++) {
		if (fr >= 0) {
			break;
		}
		if (real[i].clip[1] != real[i - 1].clip[1] && real[i - 1].pos[1][1] != 0) {
			fr = (int)i;
		}
	}
	for (int i = 1; i < en; i++) {
		if (te >= 0) {
			break;
		}
		if (eng[i].clip[1] != eng[i - 1].clip[1]) {
			te = i;
		}
	}
	printf("test: placement against %s\n  player 2's first clip change: real frame %d (clip %u -> %u), engine tick %d (%u -> %u)\n", dp, fr,
		fr > 0 ? real[fr - 1].clip[1] : 0, fr > 0 ? real[fr].clip[1] : 0, te, te > 0 ? eng[te - 1].clip[1] : 0, te > 0 ? eng[te].clip[1] : 0);
	if (fr < 0 || te < 0) {
		printf("no alignment; skipped\nOK\n"); return 0;
	}
	char const *const tk = getenv("BUST_PLACE_TICKS");
	int const ticks = tk && *tk ? atoi(tk) : 400, from = -te + 1;
	f64 worst[2] = { 0, 0 };
	for (int w = from; w < ticks; w += 50) {
		f64 we[2] = { 0, 0 }, wd[2] = { 0, 0 };
		int clip_diff = 0;
		for (int d = w; d < w + 50 && d < ticks; d++) {
			int const ri = fr + d, ei = te + d;
			if (ri < 0 || ei < 0 || ri >= (int)n || ei >= en) {
				continue;
			}
			for (int p = 0; p < 2; p++) {
				f64 const dx = real[ri].pos[p][0] - eng[ei].pos[p][0], dz = real[ri].pos[p][2] - eng[ei].pos[p][2];
				f64 const e = sqrt(dx * dx + dz * dz);
				if (e > we[p]) {
					we[p] = e;
				}
				if (d >= 0 && e > worst[p]) {
					worst[p] = e;
				}
				f64 const ddx = (f32)real[ri].pos[p][0] - eng[ei].drawn[p][0], ddz = (f32)real[ri].pos[p][2] - eng[ei].drawn[p][2];
				if (sqrt(ddx * ddx + ddz * ddz) > wd[p]) {
					wd[p] = sqrt(ddx * ddx + ddz * ddz);
				}
			}
			clip_diff += real[ri].clip[0] != eng[ei].clip[0] || real[ri].clip[1] != eng[ei].clip[1];
		}
		printf("  ticks %+5d..%+5d: P1 %6.1f  P2 %6.1f  drawn P1 %6.1f  P2 %6.1f  (clips differ on %d)\n", w, w + 49, we[0], we[1], wd[0], wd[1], clip_diff);
	}
	printf("  worst after the alignment: P1 %.1f, P2 %.1f units\n", worst[0], worst[1]);
	CHECK(worst[0] < 20 && worst[1] < 20, "the placements stay within 20 units of the real game's");
	bust_setup_free(&s);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
