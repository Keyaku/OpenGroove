/* test_fx_replay.c — the dancers' spark-burst effects (game/fx) against per-frame captures of the real game.
 *
 * tools/trace/battle_dump.lua with
 *   BD_REGIONS="p1+0:8,p1+36f4:c,p1+43b8:8,p1+4444:30c,p2+0:8,p2+36f4:c,p2+43b8:8,p2+4444:30c"
 * writes per battle frame, for both dancers, the CharStruct's kind / side bytes, the root (CH_ROOT_POS), the scale words
 * (+0x43b8) and the effect block (+0x4444: ten 0x4c-byte records, the kind at +0x4730, first / count at +0x4734 / 38,
 * the variant, timer and anchor up to +0x474f). For every frame whose effect block changed, the test loads it into
 * bust_fx, runs one game frame, or starts the effect when its kind changed (the start comes after that frame's draw:
 * the first update is the next frame's), and compares the whole block. Freedom searched only on a miss: up to 16 rand draws before the effect's.
 *
 * Captures: proprietary/re/fx/<NAME>.bin (or the directory BUST_FX_CAPTURES); game data, skipped without them.
 */
#include "../src/game/fx.h"
#include "testutil.h"

static int failures;

enum {
	PLAYER = 808,
	BLK = 16 + 2 * PLAYER,
};
#define P(m, p) ((m) + 16 + PLAYER * (p))
#define FXB(m, p) (P(m, p) + 28)   /* +0x4444 */
#define FXW(m, p, off) (FXB(m, p) + ((off) - 0x4444))

static void load(u8 const *const m, int p, int stage, bust_fx *const fx)
{
	memset(fx, 0, sizeof *fx);
	for (int i = 0; i < BUST_FX_RECS; i++) {
		u8 const *const r = FXB(m, p) + 0x4c * i;
		bust_fx_rec *const x = &fx->rec[i];
		x->x = (s32)rd32(r); x->y = (s32)rd32(r + 4);
		x->alpha = (s32)rd32(r + 0x20); x->g = (s32)rd32(r + 0x24); x->b = (s32)rd32(r + 0x28);
		x->radius = (s32)rd32(r + 0x2c); x->angle = (s32)rd32(r + 0x30); x->angle_spin = (s32)rd32(r + 0x34);
		x->f38 = (s32)rd32(r + 0x38); x->f3c = (s32)rd32(r + 0x3c); x->fading = (s32)rd32(r + 0x40);
		x->spin = (s32)rd32(r + 0x44); x->spawn_delay = (s32)rd32(r + 0x48);
	}
	for (int i = 0; i < 8; i++) {
		u8 const *const r = FXB(m, p) + 0x4c * i;
		for (int k = 0; k < 3; k++) {
			fx->rise[i].pos[k] = (s32)rd32(r + 4 * k);
		}
		fx->rise[i].shade = (s32)rd32(r + 0x20); fx->rise[i].radius = (s32)rd32(r + 0x2c); fx->rise[i].angle = (s32)rd32(r + 0x30);
		fx->rise[i].frame = (s32)rd32(r + 0x34); fx->rise[i].age = (s32)rd32(r + 0x38); fx->rise[i].tick = (s32)rd32(r + 0x3c);
		fx->rise[i].index = (s32)rd32(r + 0x40); fx->rise[i].size = (s32)rd32(r + 0x44); fx->rise[i].blend = (s32)rd32(r + 0x48);
	}
	fx->rise_first = (s32)rd32(FXW(m, p, 0x4734));
	fx->rise_count = (s32)rd32(FXW(m, p, 0x4738));
	fx->rise_timer = (s32)rd32(FXW(m, p, 0x4740));
	fx->rise_variant = (int)(s32)rd32(FXW(m, p, 0x473c));
	for (int k = 0; k < 3; k++) {
		fx->root[k] = (s32)rd32(P(m, p) + 8 + 4 * k);
	}
	int const kind = P(m, p)[2];
	fx->couple = kind == 10 ? 1 + (P(m, p)[3] & 1) : 0;
	fx->special_stage = stage == 11;
	fx->intensity = (s32)rd32(P(m, p) + 24);   /* +0x43bc */
}

static int kind_of(u8 const *const m, int p) { return (int)(s32)rd32(FXW(m, p, 0x4730)); }

static bool same(bust_fx const *const a, bust_fx const *const b, int const kind, char *why)
{
	bool ok = true;
	if (kind == 1 || kind == 2 || kind == 0x66) {
		for (int i = 0; i < 8; i++) {
			if (memcmp(&a->rise[i], &b->rise[i], sizeof a->rise[i])) {
				ok = false;
				if (strlen(why) < 600) {
					sprintf(why + strlen(why), " rise%d(pos %d,%d,%d/%d,%d,%d sh %d/%d r %d/%d age %d/%d tk %d/%d sz %d/%d bl %d/%d fr %d/%d an %d/%d)", i, a->rise[i].pos[0], a->rise[i].pos[1], a->rise[i].pos[2], b->rise[i].pos[0], b->rise[i].pos[1], b->rise[i].pos[2], a->rise[i].shade, b->rise[i].shade, a->rise[i].radius, b->rise[i].radius, a->rise[i].age, b->rise[i].age, a->rise[i].tick, b->rise[i].tick, a->rise[i].size, b->rise[i].size, a->rise[i].blend, b->rise[i].blend, a->rise[i].frame, b->rise[i].frame, a->rise[i].angle, b->rise[i].angle);
				}
			}
		}
		if (a->rise_first != b->rise_first || a->rise_count != b->rise_count || a->rise_timer != b->rise_timer) {
			ok = false; strcat(why, " counters");
		}
	} else {
		/* record 9's first 0x40 bytes are the sprite cells (+0x46f0, eight {u, v, w, h}), not effect state */
		for (int i = 0; i < BUST_FX_RECS; i++) {
			if (i < 9 ? memcmp((u8 const *)&a->rec[i] + 8, (u8 const *)&b->rec[i] + 8, sizeof a->rec[i] - 8) != 0 :
				(a->rec[9].fading != b->rec[9].fading || a->rec[9].spin != b->rec[9].spin || a->rec[9].spawn_delay != b->rec[9].spawn_delay)) {
				ok = false;
				if (strlen(why) < 400) {
					sprintf(why + strlen(why), " rec%d(xy %d,%d/%d,%d a %d/%d gb %d,%d/%d,%d r %d/%d ang %d/%d as %d/%d 38 %d/%d 3c %d/%d f %d/%d sp %d/%d d %d/%d)", i,
						a->rec[i].x, a->rec[i].y, b->rec[i].x, b->rec[i].y, a->rec[i].alpha, b->rec[i].alpha, a->rec[i].g, a->rec[i].b, b->rec[i].g, b->rec[i].b,
						a->rec[i].radius, b->rec[i].radius, a->rec[i].angle, b->rec[i].angle, a->rec[i].angle_spin, b->rec[i].angle_spin,
						a->rec[i].f38, b->rec[i].f38, a->rec[i].f3c, b->rec[i].f3c, a->rec[i].fading, b->rec[i].fading,
						a->rec[i].spin, b->rec[i].spin, a->rec[i].spawn_delay, b->rec[i].spawn_delay);
				}
			}
		}
	}
	return ok;
}

/* Whether one game frame from m0 (a frame, the start, or the start and a frame) reproduces mt's block of player p. The dump
 * is taken at a vsync, which can fall inside a game frame (2 ticks): the frame's start may be followed by its update or
 * not, and the root may already be the next frame's. Up to 128 rand draws are made before the effect's (the frame's others). */
/* The head captures (<NAME>.head.bin, from the same dump): per frame the 16-byte header, then per player +0x36f0..f3 and
 * nodes 0..31's +0x40..+0x5f (dump_split.py "p1+36f0:4,p1+40:20@100*32,p2+36f0:4,p2+40:20@100*32"). The orbit's anchor
 * (0x8001a964): the head node's translation (+0x54) plus twice its matrix's column 1 (+0x42, +0x48, +0x4e). */
enum {
	HEAD_PLAYER = 4 + 32 * 0x20,
	HEAD_BLK = 16 + 2 * HEAD_PLAYER,
};
static u8 const *heads;   /* the head capture of the current capture, or NULL */
static u8 const *fx_capture_base;   /* the current capture's first frame */

static void head_of(u8 const *const h, int p, s32 out[3])
{
	u8 const *const b = h + 16 + HEAD_PLAYER * p, *n = b + 4 + 0x20 * b[2];
	for (int k = 0; k < 3; k++) {
		out[k] = (s32)rd32(n + 0x14 + 4 * k) + 2 * (s16)rd16(n + 2 + 6 * k);
	}
}

static bool replay(u8 const *m0, u8 const *const mt, int p, int stage, char *why, bool *searched)
{
	u8 const *h0 = NULL, *ht = NULL;   /* the head blocks of m0 / mt */
	static bust_fx run, want;
	int const k0 = kind_of(m0, p), k1 = kind_of(mt, p);
	load(mt, p, stage, &want);
	char first[1024] = "";
	if (heads) {
		h0 = heads + (size_t)((m0 - fx_capture_base) / BLK) * HEAD_BLK;
		ht = heads + (size_t)((mt - fx_capture_base) / BLK) * HEAD_BLK;
	}
	for (int v = 0; v < 12; v++) {
		int const op = (v >> 1) % 3;   /* 0 a frame, 1 the start, 2 the start and a frame */
		bool const late_head = v >= 6;   /* the head read at the next dump (a dump inside the frame) */
		if (late_head && !heads) {
			break;
		}
		if (op && k1 == 0) {
			break;
		}
		if (op == 0 && k1 != k0 && k1 != 0) {
			continue;
		}
		for (int n = 0; n <= 128; n++) {
			bust_rng rng;
			rng.state = rd32(m0 + 4);
			for (int k = 0; k < n; k++) {
				bust_rand(&rng);
			}
			load(m0, p, stage, &run);
			if (heads) {
				run.has_head = true; head_of(late_head ? ht : h0, p, run.head);
			}
			if (v & 1) {
				for (int c = 0; c < 3; c++) {
					run.root[c] = (s32)rd32(P(mt, p) + 8 + 4 * c);
				}
			}
			bust_fx_sprite spr[BUST_FX_SPRITES];
			if (op) {
				bust_fx_start(&run, k1, run.root, run.intensity, run.couple, run.special_stage, &rng);
			}
			if (op != 1) {
				bust_fx_frame(&run, (s32)rd32(mt + 12), &rng, spr);
			}
			why[0] = 0;
			if (same(&run, &want, k1 ? k1 : k0, why)) {
				*searched = n > 0; return true;
			}
		}
		if (!first[0]) {
			snprintf(first, sizeof first, "%s", why);
		}
	}
	snprintf(why, 1024, "%s", first);
	return false;
}

static void check_capture(char const *const path, int stage, int const allow)
{
	blob d, hd;
	if (!blob_read_file(&d, path)) {
		printf("no capture %s; skipped\n", path); return;
	}
	char hp[1200];
	snprintf(hp, sizeof hp, "%.*s.head.bin", (int)(strlen(path) - 4), path);
	bool have_heads = blob_read_file(&hd, hp);
	if (have_heads && hd.size / HEAD_BLK != d.size / BLK) {
		printf("FAIL: %s does not match its capture\n", hp); failures++; blob_free(&hd); have_heads = false;
	}
	heads = have_heads ? hd.data : NULL;
	fx_capture_base = d.data;
	int no_head = 0;
	int frames = (int)(d.size / BLK), ok = 0, tot = 0, searched = 0, split = 0;
	int kinds[0x67] = { 0 };
	bool covered[2] = { false, false };
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *m0 = d.data + (size_t)i * BLK, *m1 = m0 + BLK, *m2 = i + 2 < frames ? m1 + BLK : NULL;
		bool next_covered[2] = { false, false };
		if (rd32(m1) != rd32(m0) + 1) {
			covered[0] = covered[1] = false; continue;
		}
		for (int p = 0; p < 2; p++) {
			if (!memcmp(FXB(m0, p), FXB(m1, p), 0x30c)) {
				continue;
			}
			int const k0 = kind_of(m0, p), k1 = kind_of(m1, p);
			if (k1 == 0 && k0 == 0) {
				continue;
			}
			if (k1 < 0 || k1 > 0x66 || k0 < 0 || k0 > 0x66) {
				continue;   /* a block the dump caught being written (garbage kinds) */
			}
			if (!heads && (k0 == 1 || k1 == 1)) {
				no_head++; continue;
			}   /* the orbit needs the head node */
			tot++;
			if (k1 >= 0 && k1 < 0x67) {
				kinds[k1]++;
			}
			if (covered[p]) {
				ok++; continue;
			}
			char why[1024];
			bool srch = false, done = replay(m0, m1, p, stage, why, &srch);
			/* the vsync fell inside the effect's update: m1 is half written, the frame takes m0 to m2 */
			if (!done && m2 && rd32(m2) == rd32(m1) + 1) {
				char why2[1024];
				if (replay(m0, m2, p, stage, why2, &srch)) {
					done = true; next_covered[p] = true; split++;
				}
			}
			if (done) {
				ok++;
				if (srch) {
					searched++;
				}
			} else if (tot - ok <= 12) {
				printf("  battle frame %u P%d kind %d -> %d:%s\n", rd32(m0), p + 1, k0, k1, why);
			}
		}
		covered[0] = next_covered[0]; covered[1] = next_covered[1];
	}
	printf("%s: %d of %d changed effect frames replay (%d with rand draws first, %d caught mid-update, %d kind-1 frames without the head capture); frames by kind:", path, ok, tot, searched, split, no_head);
	for (int k = 0; k < 0x67; k++) {
		if (kinds[k]) {
			printf(" %d:%d", k, kinds[k]);
		}
	}
	printf("\n");
	if (tot - ok > allow) {
		printf("FAIL: %s: %d frames differ (at most %d expected)\n", path, tot - ok, allow); failures++;
	}
	blob_free(&d);
	if (have_heads) {
		blob_free(&hd);
	}
	heads = NULL;
}

int main(int const argc, char **const argv)
{
	(void)argc; (void)argv;
	char root[1024], dir[1100];
	char const *const env = getenv("BUST_FX_CAPTURES");
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/fx", root);
	} else {
		printf("no captures; skipped\nOK\n"); return 0;
	}
	static struct { char const *name; int stage, allow; } const caps[] = { { "FRIE", 2, 0 },
		/* HEAT as the scripted player 1 against each stage's CPU (tools/trace/dump_split.py) */
		{ "HEAT", 0, 0 }, { "STRI", 1, 0 }, { "HAM", 3, 0 }, { "KERY", 4, 0 }, { "SYOW", 5, 0 }, { "PINK", 6, 0 },
		{ "KITY", 7, 0 }, { "HIRO", 8, 0 }, { "GAS", 9, 0 }, { "KAPO", 10, 0 }, { "ROBO", 11, 0 },
		/* with the head nodes (.head.bin): kind 1 */
		{ "STRI_h", 1, 0 }, { "HAM_h", 3, 0 }, { "KERY_h", 4, 0 } };
	for (size_t i = 0; i < sizeof caps / sizeof caps[0]; i++) {
		char p[1200];
		snprintf(p, sizeof p, "%s/%s.bin", dir, caps[i].name);
		check_capture(p, caps[i].stage, caps[i].allow);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
