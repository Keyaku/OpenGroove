/* test_camera_replay.c — the battle camera director (game/camdir) against per-frame captures of the real game.
 *
 * tools/trace/battle_dump.lua with BD_RAM=600 and
 *   BD_REGIONS="0x80061300:0x1a0,0x8006875c:0x4,0x80097ac0:0x4,0x80068780:0x60,0x800684b0:0x24,0x800615b8:0x4,
 *     0x80077538:0x4,0x80069434:0x4@88*2,p1+0:8,p1+36f0:14,p1+43c8:2c,p1+58:4@100*22,p2+0:8,p2+36f0:14,p2+43c8:2c,
 *     p2+58:4@100*22,q1+36f4:c,q2+36f4:c"
 * writes per battle frame the camera's state (0x80061300..0x800614a0: eye, target, roll, mode, the path, follow, blend and
 * table words, the director's), the beat gate, the music clock, the players' scores and flags, the beat times, the scene
 * kind, the GTE H word, and per dancer its kind / side / flag 5, root, head node indices, aim, home x, floor, clip and the
 * nodes' world y (+0x58), and the partners' roots; ram.bin (battle frame 600) resolves the path sections' pointers. For every
 * frame whose camera state changed, the test loads it into bust_camdir, builds the director's inputs from the frame after
 * (the director reads them during that frame), seeds the rand with the frame's BIOS seed, runs one frame and compares the
 * whole state. Freedoms searched only on a miss: up to 64 rand draws made before the director's in that frame. The two
 * writers outside the director are applied from the capture: camera_init (the frame the camera goes from idle to the
 * intro path) and a hand command's shake (ROBO's 0x834: cam_shake becomes 0x18). The director reads the gate (but bits
 * 0x100 / 0x200 / 0x800), clock and beat times of the frame it runs in and the scores, flags, dancers and gate bits 0x100 / 0x200 / 0x800 of
 * the frame before (written after the camera).
 *
 * Captures: proprietary/re/camera/<NAME>/{dump.bin, ram.bin} (or the directory BUST_CAMERA_CAPTURES); game data.
 */
#include "../src/format/assets.h"
#include "../src/game/camdir.h"
#include "../src/game/scoring.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;

enum { BLK = 932 };
#define CAM(m, a) ((m) + 16 + ((a) - 0x80061300u))
enum {
	GATE = 432,
	CLOCK = 436,
};
#define PS(m, a) ((m) + 440 + ((a) - 0x80068780u))
enum {
	BEATS = 536,
	SCENE = 572,
	GTEH = 576,
};
#define DANCER(p) (588 + 160 * (p))
#define PARTNER(p) (908 + 12 * (p))

static u8 const *ram;
static size_t ram_size;
static u8 const *at(u32 a) { a &= 0x1fffffu; return a + 4 <= ram_size ? ram + a : NULL; }
static u32 ram32(u32 const a) { u8 const *const p = at(a); return p ? rd32(p) : 0; }

typedef struct { bust_rng rng; int stage; } user_t;
static s32 urand(void *const u) { return bust_rand(&((user_t *)u)->rng); }
static u8 const *cut_path(void *const u, int i)
{
	(void)u;
	u32 const table = ram32(0x800615a0u), paths = ram32(table + 4);
	return paths ? at(ram32(paths + 4u * (u32)i)) : NULL;
}
static u8 const *stage_path(void *const u, int i)
{
	(void)u;
	u32 const idx = ram32(ram32(0x80097a2cu) + 0x68);
	return idx ? at(ram32(idx + 4u * (u32)i)) : NULL;
}
static void clip_root(void *const u, int p, int const last, s32 out[3]) { (void)u; (void)p; (void)last; out[0] = out[1] = out[2] = 0; }

static void cap_v3(u8 const *p, s32 out[3])
{
	for (int k = 0; k < 3; k++) {
		out[k] = (s32)rd32(p + 4 * k);
	}
}

static void load_cam(u8 const *const m, bust_camdir *const c)
{
	cap_v3(CAM(m, 0x80061470u), c->eye);
	cap_v3(CAM(m, 0x800613f0u), c->target);
	c->roll = (s32)rd32(CAM(m, 0x80061490u));
	c->gte_h = (int)rd32(m + GTEH);
	c->mode = (bust_cam_mode)rd32(CAM(m, 0x80061460u));
	u32 const sec = rd32(CAM(m, 0x800613e8u));
	c->section = sec ? at(sec) : NULL;
	c->phase = rd32(CAM(m, 0x800613b0u));
	c->rate = (s32)rd32(CAM(m, 0x800613b4u));
	cap_v3(CAM(m, 0x800613b8u), c->off);
	c->flags = rd32(CAM(m, 0x800613c4u));
	c->extra_y = (s32)rd32(CAM(m, 0x800613c8u));
	c->follow_state = (s32)rd32(CAM(m, 0x80061400u));
	c->shake = (s32)rd32(CAM(m, 0x80061404u));
	c->follow_t = (s32)rd32(CAM(m, 0x800613ccu));
	c->smooth_score = (s32)rd32(CAM(m, 0x8006137cu));
	c->side = (s8)*CAM(m, 0x800613acu);
	cap_v3(CAM(m, 0x80061388u), c->def_eye);
	cap_v3(CAM(m, 0x80061398u), c->def_target);
	c->blend_t = (s32)rd32(CAM(m, 0x80061368u));
	c->blend_len = (s32)rd32(CAM(m, 0x8006136cu));
	cap_v3(CAM(m, 0x80061348u), c->blend_from_eye);
	cap_v3(CAM(m, 0x80061358u), c->blend_from_tgt);
	cap_v3(CAM(m, 0x80061328u), c->blend_to_eye);
	cap_v3(CAM(m, 0x80061338u), c->blend_to_tgt);
	c->row = rd32(CAM(m, 0x80061464u));
	c->first = (s32)rd32(CAM(m, 0x800613d0u));
	c->step = (s32)rd32(CAM(m, 0x800613d4u));
	c->step_left = (s32)rd32(CAM(m, 0x80061308u));
	c->step_len = (s32)rd32(CAM(m, 0x8006130cu));
	cap_v3(CAM(m, 0x80061318u), c->vel);
	c->intro = (int)rd32(CAM(m, 0x80061408u));
	c->gate_prev = rd32(CAM(m, 0x800613a8u));
	c->who = (int)(s32)rd32(CAM(m, 0x80061370u));
	c->tl_idx = rd16(CAM(m, 0x80061374u));
	c->tl_last_pick = (s8)*CAM(m, 0x80061376u);
	c->tl_wait_start = *CAM(m, 0x80061377u);
	c->tl_free_cam = *CAM(m, 0x80061378u);
	c->tl_wait_zero = *CAM(m, 0x80061379u);
	cap_v3(CAM(m, 0x80061430u), c->saved_eye);
	cap_v3(CAM(m, 0x80061480u), c->saved_target);
}

/* `m` is the frame the director runs in (its gate, clock and beat times), `pre` the frame before (the scores, flags and
 * dancers, and the gate bits 0x100 / 0x200 / 0x800, which the frame updates after the camera). */
static void load_env(u8 const *const m, u8 const *const pre, int const stage, bust_camdir_env *const e, user_t *const u)
{
	memset(e, 0, sizeof *e);
	/* the beat code sets the gate before the camera; the dancer and turn code set 0x100 / 0x200 / 0x800 after it (0x200: the solo starts the frame after it is set) */
	e->beat_gate = (rd32(m + GATE) & ~0xb00u) | (rd32(pre + GATE) & 0xb00u);
	e->music_clock = (s32)rd32(m + CLOCK);
	e->dt = (s32)rd32(m + 12);
	for (int p = 0; p < 2; p++) {
		e->score[p] = (s32)rd32(PS(pre, 0x80068798u + 4u * (u32)p));
		e->flags[p] = rd16(PS(pre, 0x800687b6u + 0x14u * (u32)p));
	}
	e->scene_kind = (int)rd16(m + SCENE);
	e->stage_id = stage;
	e->special_stage = bust_stage_camera_special(stage);   /* data/stages camera = special */
	e->active_player = (s8)*PS(m, 0x80068782u);
	e->beat_t0 = (s16)rd16(m + BEATS);
	e->beat_t16 = (s16)rd16(m + BEATS + 32);
	for (int p = 0; p < 2; p++) {
		u8 const *const d = pre + DANCER(p);
		bust_camdir_dancer *const x = &e->dancer[p];
		x->kind = d[2];
		x->side = d[3];
		x->flag5 = x->giant_slot = d[5] != 0;
		bust_camdir_dancer_traits(x);
		for (int k = 0; k < 4; k++) {
			x->root[k] = (s32)rd32(d + 8 + 4 + 4 * k);
		}
		for (int k = 0; k < 3; k++) {
			x->partner_root[k] = (s32)rd32(pre + PARTNER(p) + 4 * k);
		}
		u8 const *const g = d + 28;   /* +0x43c8 */
		x->cam_x = (s32)rd32(g);
		x->floor_y = (s32)rd32(g + 4);
		x->aim_y = (s32)rd32(g + 0x14);
		x->clip = (int)(s32)rd32(g + 0x28);
		u8 const *const nodes = d + 72;
		int const ha = d[8 + 2], hb = d[8 + 3];
		x->head_y[0] = ha < 22 ? (s32)rd32(nodes + 4 * ha) : 0;
		x->head_y[1] = hb < 22 ? (s32)rd32(nodes + 4 * hb) : 0;
	}
	e->user = u;
	e->rand = urand;
	e->cut_path = cut_path;
	e->stage_path = stage_path;
	e->clip_root = clip_root;
}

static bool same3(s32 const *const a, s32 const *const b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }

static int diff(bust_camdir const *const a, bust_camdir const *const b, char *why)
{
	int bad = 0;
	#define F(cond, name) do { if (!(cond)) { bad++; if (strlen(why) < 900) strcat(why, " " name); } } while (0)
	F(same3(a->eye, b->eye), "eye");
	F(same3(a->target, b->target), "target");
	F(a->roll == b->roll, "roll");
	F(a->mode == b->mode, "mode");
	F(a->section == b->section, "section");
	F(a->phase == b->phase, "phase");
	F(a->rate == b->rate, "rate");
	F(same3(a->off, b->off) && a->flags == b->flags && a->extra_y == b->extra_y, "offset");
	F(a->follow_state == b->follow_state && a->shake == b->shake && a->follow_t == b->follow_t, "follow");
	F(a->smooth_score == b->smooth_score, "smooth_score");
	F(same3(a->def_eye, b->def_eye) && same3(a->def_target, b->def_target), "def");
	F(a->blend_t == b->blend_t && a->blend_len == b->blend_len, "blend");
	F(a->intro == b->intro && a->gate_prev == b->gate_prev && a->who == b->who, "director");
	F(a->tl_idx == b->tl_idx && a->tl_last_pick == b->tl_last_pick, "timeline");
	F(same3(a->saved_eye, b->saved_eye) && same3(a->saved_target, b->saved_target), "saved");
	#undef F
	if (bad && strlen(why) < 800) {
		sprintf(why + strlen(why), " [eye %d %d %d / %d %d %d tgt %d %d %d / %d %d %d mode %d/%d]", a->eye[0], a->eye[1], a->eye[2],
			b->eye[0], b->eye[1], b->eye[2], a->target[0], a->target[1], a->target[2], b->target[0], b->target[1], b->target[2],
			a->mode, b->mode);
	}
	if (bad && getenv("CAMDBG") && strlen(why) < 800) {
		sprintf(why + strlen(why), " [intro %d/%d gate_prev %x/%x who %d/%d tl %d/%d pick %d/%d]", a->intro, b->intro, a->gate_prev, b->gate_prev,
			a->who, b->who, a->tl_idx, b->tl_idx, a->tl_last_pick, b->tl_last_pick);
	}
	if (bad && getenv("CAMDBG") && strlen(why) < 800) {
		sprintf(why + strlen(why), " [follow %d/%d shake %d/%d t %d/%d smooth %d/%d]", a->follow_state, b->follow_state, a->shake, b->shake, a->follow_t, b->follow_t,
			a->smooth_score, b->smooth_score);
	}
	return bad;
}

/* the region's first word is not the camera's: 0x80061300 is the pose pass's node counter (decomp/symbols), which with
 * some dancers differs between a game frame's two vsyncs */
static bool cam_changed(u8 const *const m0, u8 const *const m1) { return memcmp(m0 + 20, m1 + 20, 0x1a0 - 4) != 0; }

static bust_camdir base, run, want;

static void check_capture(char const *const dir, char const *const name, int const stage, int const allow)
{
	char p[1200];
	blob d, r;
	snprintf(p, sizeof p, "%s/%s/dump.bin", dir, name);
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\n", p); return;
	}
	snprintf(p, sizeof p, "%s/%s/ram.bin", dir, name);
	if (!blob_read_file(&r, p)) {
		printf("no %s; skipped\n", p); blob_free(&d); return;
	}
	ram = r.data;
	ram_size = r.size;
	int frames = (int)(d.size / BLK), ok = 0, tot = 0, searched = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1 || !cam_changed(m0, m1)) {
			continue;
		}
		want = base;
		load_cam(m1, &want);
		bool done = false;
		char why[1024] = "";
		for (int n = 0; n <= 64; n++) {
			if (done) {
				break;
			}
			run = base;
			load_cam(m0, &run);
			user_t u;
			u.rng.state = rd32(m0 + 4);
			u.stage = stage;
			for (int k = 0; k < n; k++) {
				bust_rand(&u.rng);
			}
			bust_camdir_env e;
			load_env(m1, m0, stage, &e, &u);
			bool const init = want.mode == BUST_CAM_PATH && want.intro == 0 && (run.intro != 0 || run.mode == BUST_CAM_IDLE);
			if (init) {
				bust_camdir_start(&run, &e);   /* camera_init (a round's setup) ran in this frame, not the director */
			} else {
				/* a hand command set the shake this frame (ROBO's 0x834, battle_setup); the director only counts it down */
				if (want.shake == 0x18 && run.shake != 0x18 && run.mode != BUST_CAM_FOLLOW) {
					run.shake = 0x18;
				}
				bust_camdir_frame(&run, &e);
			}
			why[0] = 0;
			if (!diff(&run, &want, why)) {
				done = true;
				if (n) {
					searched++;
				}
			} else if (n == 0) {
				char keep[1024]; strcpy(keep, why);
				if (n == 0) {
					strcpy(why, keep);
				}
			}
		}
		if (!done && getenv("CAMDBG")) {
			int si = -1, wi = -1;
			for (int k = 0; k < 21; k++) {
				if (cut_path(NULL, k) == run.section) {
					si = k;
				}
				if (cut_path(NULL, k) == want.section) {
					wi = k;
				}
			}
			for (int k = 0; k < 16 && stage == 11; k++) {
				if (stage_path(NULL, k) == run.section) {
					si = 100 + k;
				}
				if (stage_path(NULL, k) == want.section) {
					wi = 100 + k;
				}
			}
			printf("    dbg %u: score m0 %d %d m1 %d %d smooth %d->%d/%d sec %d/%d off %d %d %d / %d %d %d fl %u/%u\n", rd32(m0),
				(s32)rd32(PS(m0, 0x80068798u)), (s32)rd32(PS(m0, 0x8006879cu)), (s32)rd32(PS(m1, 0x80068798u)), (s32)rd32(PS(m1, 0x8006879cu)),
				(s32)rd32(CAM(m0, 0x8006137cu)), run.smooth_score, want.smooth_score, si, wi, run.off[0], run.off[1], run.off[2],
				want.off[0], want.off[1], want.off[2], run.flags, want.flags);
		}
		tot++;
		if (done) {
			ok++;
		} else if (tot - ok <= 12) {
			printf("  %s battle frame %u (gate %x):%s\n", name, rd32(m0), rd32(m1 + GATE), why);
		}
	}
	printf("%s: %d of %d changed frames replay (%d with rand draws before the director's)\n", name, ok, tot, searched);
	if (tot - ok > allow) {
		printf("FAIL: %s: %d frames differ (at most %d expected)\n", name, tot - ok, allow); failures++;
	}
	blob_free(&r);
	blob_free(&d);
	ram = NULL;
}

int main(int const argc, char **const argv)
{
	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no EXE; skipped\nOK\n"); return 0;
	}
	if (!bust_camdir_load(&base, &exe)) {
		printf("FAIL: the director's tables do not load\n"); return 1;
	}
	bust_assets *const assets = argc > 1 ? bust_assets_open(argv[1]) : NULL;
	if (!assets || !bust_content_ensure_default(assets)) {
		printf("no content scripts; skipped\nOK\n"); return 0;
	}
	char root[1024], dir[1100];
	char const *const env = getenv("BUST_CAMERA_CAPTURES");
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/camera", root);
	} else {
		printf("no captures; skipped\nOK\n"); return 0;
	}
	static struct { char const *name; int stage, allow; } const caps[] = {
		{ "FRIE", 2, 0 }, { "FRIE_score", 2, 0 }, { "ROBO", 11, 0 }, { "FRIE_end", 2, 0 }, { "FRIEs_end", 2, 0 }, { "FRIE_solo", 2, 0 }, { "STRI", 2, 0 },
		{ "HIRO_p1", 5, 0 },
		{ "KITY_win", 2, 0 },   /* KITY as player 1 on stage 2, played to her win: the result shot and the finale (BD_SLOT=9 BD_TO=8800) */   /* HIRO as player 1 on stage 5, a played round (BD_SLOT=6 BD_STAGE=5 BD_PLAY=1) */
	};
	for (size_t i = 0; i < sizeof caps / sizeof caps[0]; i++) {
		check_capture(dir, caps[i].name, caps[i].stage, caps[i].allow);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
