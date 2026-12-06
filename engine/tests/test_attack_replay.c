/* test_attack_replay.c — the dancers' attack effects (game/attack) against per-frame captures of the real game.
 *
 * FRIE's orb, player 2 (the CPU on FRIE's stage, which attacks once a scripted player 1 leads with a combo: BD_PLAY=1,
 * .claude/docs/mechanics/AI.md): tools/trace/battle_dump.lua with
 *   BD_REGIONS="0x801e0210:0x70,p1+36f4:c,p2+36f4:c,p2+43f0:4,p2+3714:30,0x8006875c:0x4"
 * writes per battle frame the orb's block (player 1's 0x801dc9fc..0x801dca58 plus 0x381c, where player 2's copy of the
 * overlay runs), both dancers' roots and player 2's clip. For every frame whose orb changed, the test loads it into
 * the orb script's state (scripts/effects/orb.lua), runs one frame (the per-frame function 0x801dc1d0) and compares the block. A frame where the attack clip's
 * event fired (0x801dbc94: argument 1 summons, 3 throws) runs the event first, its clip timer searched from the speed it
 * set (0x400 / timer).
 *
 * Captures: proprietary/re/attack/<NAME>.bin (or the directory BUST_ATTACK_CAPTURES); game data, skipped without them.
 */
#include "../src/format/assets.h"
#include "../src/game/attack.h"
#include "../src/game/tables.h"
#include "../src/script/content.h"
#include "../src/script/effect.h"
#include "testutil.h"

static int failures;

enum { BLK = 208 };
#define ORB(m, a) ((m) + 16 + ((a) + 0x381cu - 0x801e0210u))
#define ROOT(m, p) ((m) + 128 + 12 * (p))

/* The orb's block (the script's state, scripts/effects/orb.lua) as a Lua table constructor. */
typedef struct { s32 corner[4], pos[3], delta[3], start[3], size, amp, t, speed, age, reveal; int on, mode, cued; } orb_block;

static void load(u8 const *const m, orb_block *const o)
{
	memset(o, 0, sizeof *o);
	for (int k = 0; k < 4; k++) {
		o->corner[k] = (s32)rd32(ORB(m, 0x801dc9fcu + 4u * (u32)k));
	}
	for (int k = 0; k < 3; k++) {
		o->pos[k] = (s32)rd32(ORB(m, 0x801dca0cu + 4u * (u32)k));
		o->delta[k] = (s32)rd32(ORB(m, 0x801dca1cu + 4u * (u32)k));
		o->start[k] = (s32)rd32(ORB(m, 0x801dca2cu + 4u * (u32)k));
	}
	o->size = (s32)rd32(ORB(m, 0x801dca3cu));
	o->amp = (s32)rd32(ORB(m, 0x801dca40u));
	o->t = (s32)rd32(ORB(m, 0x801dca44u));
	o->speed = (s32)rd32(ORB(m, 0x801dca48u));
	o->age = (s32)rd32(ORB(m, 0x801dca4cu));
	o->on = *ORB(m, 0x801dca50u) != 0;
	o->mode = *ORB(m, 0x801dca51u);
	o->reveal = (s32)rd32(ORB(m, 0x801dca54u));
	o->cued = *ORB(m, 0x801dca58u) != 0;
}

/* Sets the script's orb from the block. */
static void put(bust_attack const *const a, orb_block const *const o)
{
	char e[512];
	snprintf(e, sizeof e, "(function() self.corner = { %d, %d, %d, %d }; self.pos = { %d, %d, %d }; self.delta = { %d, %d, %d }; "
		"self.start = { %d, %d, %d }; self.size, self.amp, self.t, self.speed, self.age, self.reveal = %d, %d, %d, %d, %d, %d; "
		"self.on, self.mode, self.cued = %s, %d, %s end)()", o->corner[0], o->corner[1], o->corner[2], o->corner[3], o->pos[0], o->pos[1],
		o->pos[2], o->delta[0], o->delta[1], o->delta[2], o->start[0], o->start[1], o->start[2], o->size, o->amp, o->t, o->speed,
		o->age, o->reveal, o->on ? "true" : "false", o->mode, o->cued ? "true" : "false");
	bust_effect_eval(a, e, 0);
}

/* Whether the script's orb equals the block. */
static bool same(bust_attack const *const a, orb_block const *const o)
{
	char e[512];
	snprintf(e, sizeof e, "self.corner[1] == %d and self.corner[2] == %d and self.corner[3] == %d and self.corner[4] == %d and "
		"self.pos[1] == %d and self.pos[2] == %d and self.pos[3] == %d and self.size == %d and self.amp == %d and self.t == %d and "
		"self.speed == %d and self.age == %d and self.reveal == %d and self.on == %s and self.mode == %d and self.cued == %s",
		o->corner[0], o->corner[1], o->corner[2], o->corner[3], o->pos[0], o->pos[1], o->pos[2], o->size, o->amp, o->t, o->speed,
		o->age, o->reveal, o->on ? "true" : "false", o->mode, o->cued ? "true" : "false");
	return bust_effect_eval(a, e, 0) != 0;
}

static void check_frie(char const *const path)
{
	blob d;
	if (!blob_read_file(&d, path)) {
		printf("no capture %s; skipped\n", path); return;
	}
	int frames = (int)(d.size / BLK), ok = 0, tot = 0, events = 0, ev_ok = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *m0 = d.data + (size_t)i * BLK, *m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1 || !memcmp(ORB(m0, 0x801dc9fcu), ORB(m1, 0x801dc9fcu), 0x60)) {
			continue;
		}
		orb_block want, before;
		load(m1, &want);
		load(m0, &before);
		int arg = 0;
		if (want.mode == 1 && want.on && (!before.on || before.mode != 1)) {
			arg = 1;
		} else if (want.mode == 3 && (before.mode != 3 || want.t < before.t || (want.speed != before.speed))) {
			arg = 3;
		}
		bool done = false;
		for (int variant = 0; variant < 4; variant++) {
			if (done) {
				break;
			}
			bool const with_frame = variant & 1;
			u8 const *const rm = (variant & 2) ? m1 : m0;
			for (s32 timer = arg == 3 ? 1 : 0; timer <= (arg == 3 ? 600 : 0); timer++) {
				if (done) {
					break;
				}
				if (arg == 3 && 0x400 / timer != want.speed) {
					continue;
				}
				static bust_attack a;
				bust_attack_init(&a, 2, 1);
				put(&a, &before);
				bust_rng rng;
				rng.state = rd32(m0 + 4);
				s32 own[3], other[3];
				for (int k = 0; k < 3; k++) {
					own[k] = (s32)rd32(ROOT(rm, 1) + 4 * k); other[k] = (s32)rd32(ROOT(rm, 0) + 4 * k);
				}
				if (arg) {
					bust_attack_body body;
					memset(&body, 0, sizeof body);
					bust_attack_event(&a, NULL, arg, timer, own, other, 132, false, &body, &body, &rng);
					if (with_frame) {
						bust_attack_frame(&a, (s32)rd32(m1 + 12), &rng, false, NULL, NULL);
					}
				} else {
					if (variant) {
						break;
					}
					bust_attack_frame(&a, (s32)rd32(m1 + 12), &rng, false, NULL, NULL);
				}
				if (same(&a, &want)) {
					done = true;
				}
			}
		}
		tot++;
		if (arg) {
			events++;
			if (done) {
				ev_ok++;
			}
		}
		if (done) {
			ok++;
		} else if (tot - ok <= 10) {
			printf("  battle frame %u (event %d): mode %d/%d on %d/%d t %d/%d pos %d %d %d / %d %d %d corner0 %d/%d\n", rd32(m0), arg,
				before.mode, want.mode, before.on, want.on, before.t, want.t, before.pos[0], before.pos[1], before.pos[2],
				want.pos[0], want.pos[1], want.pos[2], before.corner[0], want.corner[0]);
		}
	}
	printf("%s: %d of %d changed orb frames replay (%d of %d events)\n", path, ok, tot, ev_ok, events);
	if (ok != tot) {
		printf("FAIL: %s: %d frames differ\n", path, tot - ok); failures++;
	}
	blob_free(&d);
}


/* ---- every dancer: the whole player-2 overlay copy, a Lua adapter per effect ----
 *
 * The other dancers' captures: HEAT as a scripted player 1 against the CPU on each stage, cut by
 * tools/trace/dump_split.py to
 *   "0x801de000:0x381c,p1+36f0:14,p2+36f0:14,p1+43c8:c,p2+43c8:c,p2+43f0:4,0x8006875c:0x4,0x80068780:0x60,
 *    p1+2c:34@100*32,p2+2c:34@100*32,p1+0:8,p2+0:8,q1+36f4:c,q2+36f4:c"
 * (player 2's copy of its overlay, P1 address + 0x381c; head / chest / root, the placements, player 2's clip, the gate,
 * both PlayerStates, both dancers' nodes 0..31 (+0x40 the world MATRIX, +0x54 its translation), the kind bytes, the
 * companions' roots). bust.dancer.point maps through the captured node matrices. tests/attack_replay/<effect>.lua defines load(self, mem) (the script's state from the overlay
 * block) and diff(self, mem) (nil when the state equals it, else what differs), reading the block by P1 address
 * through rd8 / rd16 / rd32 / s16 / s32 (preamble below). A changed frame replays when one game frame, or the clip's
 * event (each of the dancer's arguments, the timer searched) alone, before or after it, reproduces the next block, with up to
 * 16 rand draws made before the effect's. */
enum { G_OVL = 16 };
#define G_BODY(m, p) ((m) + 0x382c + 0x14 * (p))
#define G_HOME(m, p) ((m) + 0x3854 + 0xc * (p))
#define G_CLIP(m) ((m) + 0x386c)
#define G_GATE(m) ((m) + 0x3870)
#define G_PS(m, p) ((m) + 0x3874 + 0x30 + 0x14 * (p))   /* PlayerState 0x800687b0 + 0x14 * side */
#define G_NODE(m, p, n) ((m) + 0x38d4 + 0x680 * (p) + 0x34 * (n) - 0x2c)   /* + a CharStruct node offset (+0x2c..+0x5f) */
enum { G_BLK = 0x45fc };

static char const preamble[] =
	"local self, mem = ...\n"
	"local function rd8(a) return string.byte(mem, a - 0x801da7e4 + 1) end\n"
	"local function rd16(a) return rd8(a) | rd8(a + 1) << 8 end\n"
	"local function rd32(a) return rd16(a) | rd16(a + 2) << 16 end\n"
	"local function s8(a) local v = rd8(a) return v >= 0x80 and v - 0x100 or v end\n"
	"local function s16(a) local v = rd16(a) return v >= 0x8000 and v - 0x10000 or v end\n"
	"local function s32(a) local v = rd32(a) return v >= 0x80000000 and v - 0x100000000 or v end\n";

static char adapter[65536];

static int ps_swap;   /* a capture with the roles swapped (player 1 the attacker): the PlayerStates are not swapped in it */
static char const *adapter_dancer = "";   /* the capture's dancer code: the adapter's DANCER (shared scripts, other addresses) */

static bool run_op(bust_attack const *const a, char const *const op, u8 const *const m, char *why, size_t const n)
{
	static char chunk[sizeof adapter + 1024];
	if (!strcmp(op, "hand_node_of")) {   /* a string: the node number */
		snprintf(chunk, sizeof chunk, "%slocal DANCER = '%s'\n%s\nreturn hand_node and tostring(hand_node(self)) or nil\n", preamble, adapter_dancer, adapter);
	} else {
		snprintf(chunk, sizeof chunk, "%slocal DANCER = '%s'\n%s\nreturn %s(self, mem)\n", preamble, adapter_dancer, adapter, op);
	}
	return bust_effect_run(a, chunk, "adapter", m + G_OVL, 0x381c, why, n);
}

typedef struct { u8 const *m; int p; int hand; } node_src;

/* the node a hand slot holds: the adapter's hand_node() over the overlay (its own copy of the slot), else the default */
static int node_hand(void *const user, int const parent)
{
	(void)parent;
	return ((node_src const *)user)->hand;
}

/* ApplyMatrix (0x8004af80's rounding: each row's sum >> 12) through node `node`'s world MATRIX, plus its translation */
static bool node_point(void *const user, int const node, s16 const v[3], s32 out[3])
{
	node_src const *const ns = (node_src const *)user;
	if (node < 0 || node >= 32) {
		return false;
	}
	u8 const *const n = G_NODE(ns->m, ns->p, node);
	for (int r = 0; r < 3; r++) {
		s64 sum = 0;
		for (int c = 0; c < 3; c++) {
			sum += (s64)(s16)rd16(n + 0x40 + 6 * r + 2 * c) * v[c];
		}
		out[r] = (s32)(sum >> 12) + (s32)rd32(n + 0x54 + 4 * r);
	}
	return true;
}

static void body_of(u8 const *const m, int const p, int const id, bust_attack_body *const b, node_src *const ns)
{
	memset(b, 0, sizeof *b);
	ns->m = m;
	ns->p = p;
	b->point = node_point;
	b->hand = node_hand;
	b->user = ns;
	b->head = G_BODY(m, p)[2];
	b->chest = G_BODY(m, p)[3];
	for (int k = 0; k < 3; k++) {
		b->pos[k] = (s32)rd32(G_BODY(m, p) + 4 + 4 * k); b->home[k] = (s32)rd32(G_HOME(m, p) + 4 * k);
	}
	b->flags = rd16(G_PS(m, p ^ ps_swap) + 6);
	b->countdown = (s16)rd16(G_PS(m, p ^ ps_swap) + 0xa);
	b->dancer = id;
	bust_char_def const *const cd = bust_content_character_id(id);
	b->scale = cd ? cd->scale : 132;
}

static bool try_one(int dancer, u8 const *m0, u8 const *m1, int skip, int const arg, s32 timer, int order, int late, char *why, size_t const n)
{
	static bust_attack a;
	bust_attack_init(&a, dancer, 1);
	char w[256];
	if (!run_op(&a, "load", m0, w, sizeof w)) {
		snprintf(why, n, "load: %s", w); return false;
	}
	bust_rng rng;
	rng.state = rd32(m0 + 4);
	for (int k = 0; k < skip; k++) {
		bust_rand(&rng);
	}
	bust_attack_body own, other;
	static node_src ns_own, ns_other;
	/* late bit 0 / 1: the attacker / player 1 already at the next dump's position (a dump inside the frame: player 1
	 * moves before player 2's event) */
	body_of(late & 1 ? m1 : m0, 1, dancer, &own, &ns_own);
	body_of(late & 2 ? m1 : m0, 0, 0, &other, &ns_other);   /* player 1 is HEAT */
	char hw[64];
	ns_own.hand = run_op(&a, "hand_node_of", m0, hw, sizeof hw) ? 0 : atoi(hw);
	ns_other.hand = 0;
	a.gate = rd32(G_GATE(late & 2 ? m1 : m0));   /* the gate word, the next dump's when it rose inside the frame */
	bust_char_def const *const cd = bust_content_character_id(dancer);
	static bust_attack_art art;
	memset(&art, 0, sizeof art);
	if (cd) {
		art.common = cd->attack_common;
		memcpy(art.uv, cd->attack_uv, sizeof art.uv);
		art.tex_u = cd->attack_origin[0]; art.tex_v = cd->attack_origin[1];
		memcpy(art.vec, cd->attack_vec, sizeof art.vec); memcpy(art.rows, cd->attack_rows, sizeof art.rows);
		memcpy(art.tab, cd->attack_tab, sizeof art.tab); memcpy(art.cells, cd->attack_cells, sizeof art.cells);
		memcpy(art.points, cd->attack_points, sizeof art.points);
	}
	s32 const dt = (s32)rd32(m1 + 12);
	if (arg >= 0 && order == 1) {
		bust_attack_frame(&a, dt, &rng, false, &own, &other);
	}
	bust_char_def const *const od = bust_content_character_id(other.dancer);
	if (arg >= 0) {
		bust_attack_event(&a, &art, arg, timer, own.pos, other.pos, od ? od->scale : 132, false, &own, &other, &rng);
	}
	if (late & 4) {
		body_of(m1, 1, dancer, &own, &ns_own);   /* the event before the pose, the update after it */
	}
	if (arg < 0 || order == 2) {
		bust_attack_frame(&a, dt, &rng, false, &own, &other);
	}
	return run_op(&a, "diff", m1, why, n);
}

static void check_generic(char const *const dir, char const *const code, int dancer, char const *const script, int const *args, int const nargs, int const allow)
{
	char path[1200], root[1024];
	blob d;
	snprintf(path, sizeof path, "%s/%s.bin", dir, code);
	adapter_dancer = code;
	ps_swap = dancer >= 12;   /* PET and SHOP: player 1's own attack */
	if (!blob_read_file(&d, path)) {
		printf("no capture %s; skipped\n", path); return;
	}
	if (!bust_test_repo_root(".", root, sizeof root)) {
		blob_free(&d); return;
	}
	char ap[1200];
	snprintf(ap, sizeof ap, "%s/engine/tests/attack_replay/%s.lua", root, script);
	FILE *const f = fopen(ap, "rb");
	if (!f) {
		printf("FAIL: no adapter %s\n", ap); failures++; blob_free(&d); return;
	}
	size_t const got = fread(adapter, 1, sizeof adapter - 1, f);
	adapter[got] = 0;
	fclose(f);
	int frames = (int)(d.size / G_BLK), ok = 0, tot = 0, events = 0, shown = 0, resets = 0, searches = 0;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *m0 = d.data + (size_t)i * G_BLK, *m1 = m0 + G_BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		static bust_attack probe;
		bust_attack_init(&probe, dancer, 1);
		char why[512] = "";
		run_op(&probe, "load", m0, why, sizeof why);
		if (run_op(&probe, "diff", m1, why, sizeof why)) {
			continue;
		}
		char first[512];
		snprintf(first, sizeof first, "%s", why);
		bool done = false, ev = false;
		for (int late = 0; late < 4; late++) {
			if (done) {
				break;
			}
			for (int skip = 0; skip <= 16; skip++) {
				if (done) {
					break;
				}
				done = try_one(dancer, m0, m1, skip, -1, 0, 0, late, why, sizeof why);
			}
		}
		if (!done) {
			snprintf(first, sizeof first, "%s", why);
		}
		bool const in_clip = !done && (rd32(G_CLIP(m0)) == 63 || rd32(G_CLIP(m1)) == 63) && searches < 24;   /* an event's search is slow: a capped number per attack */
		if (in_clip) {
			searches++;
		}
		if (rd32(G_CLIP(m1)) != 63) {
			searches = 0;   /* per attack */
		}
		for (int e = 0; e < nargs; e++) {
			if (done || !in_clip) {
				break;
			}
			for (int order = 0; order <= 2; order++) {
				if (done) {
					break;
				}
				for (int late = 0; late < 8; late++) {
					if (done) {
						break;
					}
					for (int skip = 0; skip <= 4; skip++) {
						if (done) {
							break;
						}
						for (s32 timer = 1; timer <= 400; timer++) {
							if (done) {
								break;
							}
							if (try_one(dancer, m0, m1, skip, args[e], timer, order, late, why, sizeof why)) {
								done = ev = true;
							}
						}
					}
				}
			}
		}
		if (!done) {   /* the round's start makes the effect anew (the overlay's init) */
			static bust_attack fresh;
			bust_attack_init(&fresh, dancer, 1);
			if (run_op(&fresh, "diff", m1, why, sizeof why)) {
				done = true; resets++;
			}
		}
		if (!done && in_clip && getenv("ATTACK_DBG") && (u32)atoi(getenv("ATTACK_DBG")) == rd32(m0)) {
			for (int e = 0; e < nargs; e++) {
				for (int order = 0; order <= 2; order++) {
					for (int late = 0; late < 4; late++) {
						try_one(dancer, m0, m1, 0, args[e], getenv("ATTACK_DBG_T") ? atoi(getenv("ATTACK_DBG_T")) : 100, order, late, why, sizeof why);
						printf("  dbg arg %d order %d late %d: %s\n", args[e], order, late, why);
					}
				}
			}
		}
		if (!done && in_clip && getenv("ATTACK_WHY")) {
			printf("  event try at %u: %s\n", rd32(m0), why);
		}
		tot++;
		if (ev) {
			events++;
		}
		if (done) {
			ok++;
		} else if (shown++ < 10) {
			printf("  battle frame %u: %s\n", rd32(m0), first);
		}
	}
	printf("%s: %d of %d changed frames replay (%d with an event, %d round starts)\n", path, ok, tot, events, resets);
	if (tot - ok > allow) {
		printf("FAIL: %s: %d frames differ\n", path, tot - ok); failures++;
	}
	blob_free(&d);
}

int main(int const argc, char **const argv)
{
	char root[1024], dir[1100], p[1200];
	bust_assets *const as = argc > 1 ? bust_assets_open(argv[1]) : NULL;   /* the orb is a script (data/dancers) */
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_exe exe;   /* the EXE's ratan2 table (bust_ratan2): without it the float stand-in rounds differently */
	blob eb;
	static bust_data tables;
	if (bust_test_exe_load(&exe, &eb, argv[1])) {
		bust_data_load(&tables, &exe);
	}
	char const *const env = getenv("BUST_ATTACK_CAPTURES");
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/attack", root);
	} else {
		printf("no captures; skipped\nOK\n"); return 0;
	}
	char const *const only = getenv("ATTACK_ONLY");   /* one capture (`make test` runs each as a job of its own) */
	snprintf(p, sizeof p, "%s/FRIE.bin", dir);
	if (!only || !strcmp(only, "FRIE")) {
		check_frie(p);
	}
	/* the CPU's dancer on its own stage: code, id, effect script, its attack clip's event arguments */
	static struct { char const *code; int id; char const *script; int args[3], nargs, allow; } const caps[] = {
		{ "HEAT", 0, "fireball", { 1 }, 1, 0 },
		{ "STRI", 1, "lightning", { 1 }, 1, 0 },
		{ "HAM", 3, "hand_prop", { 1, 2 }, 2, 0 },
		{ "KERY", 4, "stars", { 0, 2 }, 2, 0 },
		{ "PINK", 6, "cards", { 0, 2 }, 2, 0 },
		{ "KITY", 7, "prop_throw", { 0 }, 1, 0 },
		{ "HIRO", 8, "photo", { 0, 2 }, 2, 0 },
		{ "GAS", 9, "prop_drop", { 1 }, 1, 0 },
		{ "KAPO", 10, "shimmer", { 0 }, 1, 0 },
		{ "ROBO", 11, "shots", { 0 }, 1, 0 },
		{ "SYOW", 5, "rain", { 1 }, 1, 0 },
		/* player 1's own attack (BD_SLOT 12 / 13, the roles swapped in the capture) */
		{ "PET", 12, "rain", { 1 }, 1, 0 },
		{ "SHOP", 13, "hand_prop", { 1, 2 }, 2, 0 },
	};
	for (size_t i = 0; i < sizeof caps / sizeof caps[0]; i++) {
		if (!only || !strcmp(only, caps[i].code)) {
			check_generic(dir, caps[i].code, caps[i].id, caps[i].script, caps[i].args, caps[i].nargs, caps[i].allow);
		}
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
