/* test_ref_anim.c — the engine's clip decode and clip posing against the
 * validated Python extractor (tools/mesh/extract_char_anim.py).
 *
 * tools/ref/anim_ref.py dumps, per dancer, every clip's header and integrated
 * channels and, for four keyframes of every clip, each node's posed local and
 * world matrix as the extractor computes them. This test loads the same dancer
 * the way battle_setup.c does (the PLAYER2 archive, entries 0 and 1, the
 * per-character node map) and compares:
 *   - the clip count, keyframes, rate, group count, group ids: exactly;
 *   - every channel's value count and values: exactly;
 *   - the world matrix the REAL posing path (bust_actor_apply_clip) leaves in
 *     actor.pose[], against the reference within a small tolerance.
 *
 * With BUST_BATTLE_RAM set it also checks the same posing path against the
 * frozen battle RAM's live node matrices (below, "the battle RAM").
 *
 * The reference is asset-derived and git-ignored; it is looked up in
 * $BUST_REF_ANIM or <disc>/../re/ref/anim (regenerate it with
 * `.venv/bin/python tools/ref/anim_ref.py`). When absent the test says
 * "skipped" and passes.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/model/model.h"
#include "../src/script/content.h"

/* The dancers checked: the engine's code and the archive's padded code. */
static char const *const CODES[][2] = {
	{ "FRIE", "FRIE" }, { "HEAT", "HEAT" }, { "KITY", "KITY" }, { "ROBO", "ROBO" },
	{ "PINK", "PINK" }, { "GAS", "GAS_" }, { "STRI", "STRI" }, { "KERY", "KERY" },
	{ "HAM", "HAM_" }, { "SHOP", "SHOP" }, { "HIRO", "HIRO" }, { "KAPO", "KAPO" },
	{ "PET", "PET_" }, { "SYOW", "SYOW" },
};

/* Rotation entries are unit scale, translations are model units (~4000). */
#define TOL_ROT 2e-3f
#define TOL_POS 0.1f
enum { SHOW = 5 };

static bust_scene scene;

/* A whitespace tokeniser over the whole reference file. */
typedef struct { char *p; } tok;

static char *next(tok *t)
{
	while (*t->p == ' ' || *t->p == '\n' || *t->p == '\r' || *t->p == '\t') {
		t->p++;
	}
	if (!*t->p) {
		return NULL;
	}
	char *const s = t->p;
	while (*t->p && *t->p != ' ' && *t->p != '\n' && *t->p != '\r' && *t->p != '\t') {
		t->p++;
	}
	if (*t->p) {
		*t->p++ = 0;
	}
	return s;
}

static long inum(tok *t) { char const *const s = next(t); return s ? strtol(s, NULL, 10) : 0; }
static f32 fnum(tok *t) { char const *const s = next(t); return s ? strtof(s, NULL) : 0.0f; }

static char *read_text(char const *const path)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *buf = malloc((size_t)n + 1);
	if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
		free(buf); buf = NULL;
	}
	if (buf) {
		buf[n] = 0;
	}
	fclose(f);
	return buf;
}

typedef struct {
	long header, chan, pose;     /* mismatch counts */
	long poses, nodes;           /* compared */
	f32 worst_rot, worst_pos;
} tally;

/* The engine's load, as battle_setup.c's load_actor: entries 0 and 1 of the
 * PLAYER2 archive and the character's node map, into scene actor 0. */
static bust_actor *load_dancer(bust_assets *const assets, int const ci)
{
	bust_actor *const a = &scene.actors[0];
	bust_mesh_free(&a->mesh);
	bust_anim_free(&a->anim);
	memset(a, 0, sizeof(*a));
	a->clip = -1;
	char rel[64];
	snprintf(rel, sizeof(rel), "PLAYER2/P_%sA2.DFS", CODES[ci][1]);
	bust_archive *ar = bust_assets_archive(assets, rel);
	size_t e0s = 0, e1s = 0;
	u8 const *e0 = ar ? bust_archive_raw(ar, 0, &e0s) : NULL;
	u8 const *e1 = ar ? bust_archive_raw(ar, 1, &e1s) : NULL;
	if (!e0 || !e1) {
		return NULL;
	}
	bust_mesh_load(&a->mesh, e0, e0s);
	bust_anim_load(&a->anim, e1, e1s);
	snprintf(a->code, sizeof(a->code), "%s", CODES[ci][0]);
	a->node_map = bust_char_node_map(a->code, &a->node_map_count);
	return a;
}

/* Returns the number of failures for one dancer, or -1 when skipped. */
static long check_char(bust_assets *const assets, char const *const dir, int const ci)
{
	char const *const code = CODES[ci][0];
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s.txt", dir, code);
	char *const text = read_text(path);
	if (!text) {
		printf("%s: reference %s absent, skipped\n", code, path); return -1;
	}

	bust_actor *a = load_dancer(assets, ci);
	if (!a) {
		printf("FAIL: %s: no PLAYER2 archive\n", code); free(text); return 1;
	}

	tally t = { 0 };
	int shown_h = 0, shown_c = 0, shown_p = 0;
	tok tk = { text };
	bust_clip const *clip = NULL;
	int clip_i = -1, pose_clip = -1;
	char const *w;
	while ((w = next(&tk))) {
		if (!strcmp(w, "char")) {
			next(&tk); next(&tk);
			long nodes = inum(&tk);
			next(&tk);
			long clips = inum(&tk);
			next(&tk); inum(&tk);
			if (nodes != a->mesh.node_count || clips != a->anim.clip_count) {
				t.header++;
				printf("  %s: nodes %d (ref %ld), clips %d (ref %ld)\n", code,
					a->mesh.node_count, nodes, a->anim.clip_count, clips);
			}
		} else if (!strcmp(w, "clip")) {
			clip_i = (int)inum(&tk);
			next(&tk); long kf = inum(&tk);
			next(&tk); long rate = inum(&tk);
			next(&tk); long ng = inum(&tk);
			next(&tk); inum(&tk);
			next(&tk);
			clip = clip_i < a->anim.clip_count ? &a->anim.clips[clip_i] : NULL;
			if (clip) {   /* the curves themselves are read below */
				bust_clip_hold(&a->anim.clips[clip_i]);
			}
			bool bad = !clip || clip->keyframes != kf || clip->rate != rate || clip->ngroups != ng;
			for (long g = 0; g < ng; g++) {
				long id = inum(&tk);
				if (clip && (g >= BUST_MAX_GROUPS || clip->node_ids[g] != id)) {
					bad = true;
				}
			}
			if (bad) {
				t.header++;
				if (shown_h++ < SHOW) {
					printf("  %s clip %d: header kf %d/%ld rate %d/%ld groups %d/%ld\n", code, clip_i,
						clip ? clip->keyframes : -1, kf, clip ? clip->rate : -1, rate,
						clip ? clip->ngroups : -1, ng);
				}
			}
		} else if (!strcmp(w, "ch")) {
			int c = (int)inum(&tk);
			long cnt = inum(&tk);
			bust_channel const *ch = clip && c < clip->nchannels ? &clip->channels[c] : NULL;
			bool const bad = !ch || ch->count != cnt;
			long first = -1, ev = 0, rv = 0;
			for (long k = 0; k < cnt; k++) {
				long v = inum(&tk);
				if (ch && k < ch->count && ch->values[k] != v && first < 0) {
					first = k; ev = ch->values[k]; rv = v;
				}
			}
			if (bad || first >= 0) {
				t.chan++;
				if (shown_c++ < SHOW) {
					printf("  %s clip %d ch %d: count %d/%ld, first value diff at %ld (%ld vs ref %ld)\n",
						code, clip_i, c, ch ? ch->count : -1, cnt, first, ev, rv);
				}
			}
		} else if (!strcmp(w, "pose")) {
			pose_clip = (int)inum(&tk);
			int k = (int)inum(&tk);
			next(&tk); inum(&tk); inum(&tk); inum(&tk);
			bust_actor_apply_clip(a, pose_clip, k);
			t.poses++;
			(void)k;
		} else if (!strcmp(w, "n")) {
			int n = (int)inum(&tk);
			inum(&tk);
			next(&tk);
			for (int i = 0; i < 12; i++) {
				fnum(&tk);
			}
			next(&tk);
			f32 W[12];
			for (int i = 0; i < 12; i++) {
				W[i] = fnum(&tk);
			}
			if (n >= a->mesh.node_count) {
				t.pose++; continue;
			}
			/* a second-root part the clip's events have swapped in (model/hand_swaps.h) is posed in its slot, which the
			 * Python extractor does not model */
			bool swapped = false;
			for (int q = 0; q < a->mesh.node_count && !swapped; q++) {
				swapped = a->hand_alt[q] == n && n != 0;
			}
			if (swapped) {
				continue;
			}
			t.nodes++;
			/* the extractor's node 0 takes root / 2, the engine's root x 16 (scene.c): node 0's chain differs by 31/32 of it */
			bool under0 = false;
			for (int q = n, guard = 0; q >= 0 && q < a->mesh.node_count && guard < BUST_MAX_NODES; q = a->mesh.nodes[q].parent, guard++) {
				if (q == 0) {
					under0 = true; break;
				}
			}
			f32 dr = 0.0f, dp = 0.0f;
			for (int i = 0; i < 3; i++) {
				for (int j = 0; j < 4; j++) {
					f32 const e = a->pose[n].m[i][j] - (j == 3 && under0 ? a->pose[0].m[i][3] * (31.0f / 32.0f) : 0.0f);
					f32 const d = fabsf(e - W[i * 4 + j]);
					if (j < 3) {
						if (d > dr) {
							dr = d;
						}
					} else if (d > dp) {
						dp = d;
					}
				}
			}
			if (dr > t.worst_rot) {
				t.worst_rot = dr;
			}
			if (dp > t.worst_pos) {
				t.worst_pos = dp;
			}
			if (dr > TOL_ROT || dp > TOL_POS) {
				t.pose++;
				if (shown_p++ < SHOW) {
					printf("  %s clip %d node %d: world |dR| %.4f |dT| %.2f (T %.1f %.1f %.1f vs ref %.1f %.1f %.1f)\n",
						code, pose_clip, n, dr, dp, a->pose[n].m[0][3], a->pose[n].m[1][3],
						a->pose[n].m[2][3], W[3], W[7], W[11]);
				}
			}
		}
	}
	free(text);
	long fails = t.header + t.chan + t.pose;
	printf("%s: %d clips, header mismatches %ld, channel mismatches %ld, posed nodes %ld/%ld off "
		"(%ld poses; worst |dR| %.5f, |dT| %.3f)\n", code, a->anim.clip_count, t.header, t.chan,
		t.pose, t.nodes, t.poses, t.worst_rot, t.worst_pos);
	return fails;
}

/* ── the battle RAM ──────────────────────────────────────────────────────────
 * The frozen FRIE-vs-FRIE capture holds each body node's live world matrix at
 * WorkCel + node * 0x100 + 0x6c (R, s16 4096 = 1.0) / + 0x80 (T, s32), which
 * is A * pose_n with A = VIEW * P_player the same for every node. A is fitted
 * by least squares from the 21 body nodes (its 3x3 from the rotations, then
 * its translation), so the check needs neither the camera nor the placement;
 * the residual is how far the engine's pose is from the game's. Every clip
 * and keyframe is searched, then quarter steps between the best keyframe and
 * its neighbours (the dancer may be between two stored keyframes). The
 * RAM's entries are scaled by ~0.05 and stored as s16, so a few units of 4096
 * is its rounding. The nodes the clip does not drive (FRIE 13 and 14) are
 * left out of the fit and reported apart: the game moves them by something
 * other than the rest euler. */
enum { RAM_BODY = 21 };
#define RAM_TOL_R 6.0f    /* measured 2.8 at clip 60 keyframe 12 */
#define RAM_TOL_T 16.0f   /* measured 9.7: the RAM composes T in fixed point down the chain */

static u8 *ram;
static bool dump_nodes;

static mat4 ram_world(u32 const wc, int n)
{
	u32 const b = (wc + (u32)n * 0x100) & 0x1fffff;
	mat4 m = mat_identity();
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			m.m[i][j] = (f32)le16s(ram + b + 0x6c + 2 * (3 * i + j)) / 4096.0f;
		}
		m.m[i][3] = (f32)le32s(ram + b + 0x80 + 4 * i);
	}
	return m;
}

static bool inv3(double const a[3][3], double o[3][3])
{
	double const c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1];
	double const c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2];
	double const c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
	double const det = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
	if (fabs(det) < 1e-12) {
		return false;
	}
	o[0][0] = c00 / det;
	o[1][0] = c01 / det;
	o[2][0] = c02 / det;
	o[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / det;
	o[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / det;
	o[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / det;
	o[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / det;
	o[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / det;
	o[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / det;
	return true;
}

/* Fits A to M_n = A * pose_n over the clip-driven body nodes and returns the
 * worst residual: rotation entries in the RAM's units (4096 = 1.0),
 * translation in the RAM's units. With `unmapped` the residual is instead
 * taken over the body nodes the clip does not drive (FRIE 13 and 14). */
static bool driven(bust_actor const *const a, int n)
{
	return n == 0 || (a->node_map && n < a->node_map_count && a->node_map[n] >= 0);
}

static void fit_err_sel(bust_actor const *const a, mat4 const *const M, bool const unmapped, f32 *const er, f32 *const et)
{
	double sxy[3][3] = { { 0 } }, syy[3][3] = { { 0 } }, iyy[3][3], L[3][3];
	int used = 0;
	for (int n = 0; n < RAM_BODY; n++) {
		if (driven(a, n)) {
			used++;
		}
	}
	for (int n = 0; n < RAM_BODY; n++) {
		if (driven(a, n)) {
			for (int i = 0; i < 3; i++) {
				for (int j = 0; j < 3; j++) {
					for (int k = 0; k < 3; k++) {
						sxy[i][j] += (double)M[n].m[i][k] * a->pose[n].m[j][k];
						syy[i][j] += (double)a->pose[n].m[i][k] * a->pose[n].m[j][k];
					}
				}
			}
		}
	}
	*er = *et = 1e30f;
	if (!inv3(syy, iyy)) {
		return;
	}
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			L[i][j] = 0;
			for (int k = 0; k < 3; k++) {
				L[i][j] += sxy[i][k] * iyy[k][j];
			}
		}
	}
	double t[3] = { 0, 0, 0 };
	for (int n = 0; n < RAM_BODY; n++) {
		if (driven(a, n)) {
			for (int i = 0; i < 3; i++) {
				double v = M[n].m[i][3];
				for (int k = 0; k < 3; k++) {
					v -= L[i][k] * a->pose[n].m[k][3];
				}
				t[i] += v / used;
			}
		}
	}
	*er = *et = 0.0f;
	for (int n = 0; n < RAM_BODY; n++) {
		if (driven(a, n) != unmapped) {
			for (int i = 0; i < 3; i++) {
				for (int j = 0; j < 3; j++) {
					double v = 0;
					for (int k = 0; k < 3; k++) {
						v += L[i][k] * a->pose[n].m[k][j];
					}
					f32 const d = (f32)fabs(v - M[n].m[i][j]) * 4096.0f;
					if (d > *er) {
						*er = d;
					}
				}
				double v = t[i];
				for (int k = 0; k < 3; k++) {
					v += L[i][k] * a->pose[n].m[k][3];
				}
				f32 const d = (f32)fabs(v - M[n].m[i][3]);
				if (d > *et) {
					*et = d;
				}
				if (dump_nodes) {
					printf("    node %d T[%d] %.1f\n", n, i, d);
				}
			}
		}
	}
}

static void fit_err(bust_actor const *const a, mat4 const *const M, f32 *const er, f32 *const et) { fit_err_sel(a, M, false, er, et); }

static long check_ram(bust_assets *const assets, char const *const path)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		printf("battle RAM %s absent, skipped\n", path); return 0;
	}
	ram = calloc(1, 0x200000);
	size_t const got = ram ? fread(ram, 1, 0x200000, f) : 0;
	fclose(f);
	if (got < 0x200000) {
		free(ram); printf("battle RAM short, skipped\n"); return 0;
	}
	bust_actor *const a = load_dancer(assets, 0);   /* FRIE */
	if (!a) {
		free(ram); printf("FAIL: no FRIE\n"); return 1;
	}
	long fails = 0;
	static u32 const WORKCEL[2] = { 0x80134b68, 0x801aec98 };
	for (int p = 0; p < 2; p++) {
		mat4 M[RAM_BODY];
		for (int n = 0; n < RAM_BODY; n++) {
			M[n] = ram_world(WORKCEL[p], n);
		}
		int bc = -1, bk = -1;
		f32 ber = 1e30f, bet = 1e30f, er, et;
		for (int c = 0; c < a->anim.clip_count; c++) {
			int nk = 0;
			bust_clip_hold(&a->anim.clips[c]);
			for (int ch = 0; ch < a->anim.clips[c].nchannels; ch++) {
				if (a->anim.clips[c].channels[ch].count > nk) {
					nk = a->anim.clips[c].channels[ch].count;
				}
			}
			for (int k = 0; k < nk; k++) {
				bust_actor_apply_clip(a, c, k);
				fit_err(a, M, &er, &et);
				if (er < ber) {
					ber = er; bet = et; bc = c; bk = k;
				}
			}
		}
		/* between the best keyframe and its neighbours, through the real
		 * interpolating path */
		int bf0 = bk;
		f32 bfrac = 0.0f;
		for (int f0 = bk - 1; f0 <= bk; f0++) {
			for (int q = 1; q < 4 && f0 >= 0; q++) {
				bust_actor_apply_pose(a, bc, f0, f0 + 1, (f32)q / 4.0f, 0x1000);
				fit_err(a, M, &er, &et);
				if (er < ber) {
					ber = er; bet = et; bf0 = f0; bfrac = (f32)q / 4.0f;
				}
			}
		}
		printf("RAM player %d: best clip %d keyframe %d + %.2f; the body pose vs the RAM: worst R %.1f (of 4096), T %.1f\n",
			p + 1, bc, bf0, bfrac, ber, bet);
		bust_actor_apply_pose(a, bc, bf0, bf0 + 1, bfrac, 0x1000);
		f32 uer, uet;
		dump_nodes = getenv("REF_ANIM_NODES") != NULL;
		fit_err(a, M, &er, &et);
		dump_nodes = false;
		fit_err_sel(a, M, true, &uer, &uet);
		printf("  the body nodes the clip does not drive: worst R %.1f, T %.1f\n", uer, uet);
		if (getenv("REF_ANIM_VERBOSE")) {
			for (int k = 8; k <= 16; k++) {
				bust_actor_apply_clip(a, 60, k);
				fit_err(a, M, &er, &et);
				printf("  clip 60 keyframe %d: R %.1f T %.1f\n", k, er, et);
			}
		}
		if (ber > RAM_TOL_R || bet > RAM_TOL_T) {
			fails++;
			printf("FAIL: player %d's body pose differs from the RAM by R %.1f, T %.1f\n", p + 1, ber, bet);
		}
	}
	free(ram);
	return fails;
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
	char const *const disc = argc > 1 ? argv[1] : ".";
	char dir[512];
	char const *const env = getenv("BUST_REF_ANIM");
	if (env) {
		snprintf(dir, sizeof(dir), "%s", env);
	} else {
		snprintf(dir, sizeof(dir), "%s/../re/ref/anim", disc);
	}

	printf("test: the clip decode and posing against the Python extractor\n");
	bust_assets *const assets = bust_assets_open(disc);
	if (!assets) {
		printf("no disc, skipped\nOK\n"); return 0;
	}
	bust_scene_init(&scene);
	scene.actor_count = 1;

	long failures = 0;
	int checked = 0;
	for (int i = 0; i < (int)(sizeof(CODES) / sizeof(CODES[0])); i++) {
		long const f = check_char(assets, dir, i);
		if (f < 0) {
			continue;
		}
		checked++;
		failures += f;
	}
	char const *const rp = getenv("BUST_BATTLE_RAM");
	if (rp) {
		failures += check_ram(assets, rp);
	} else {
		printf("BUST_BATTLE_RAM not set, the RAM check skipped\n");
	}
	bust_scene_free(&scene);
	bust_assets_close(assets);
	if (!checked) {
		printf("skipped\nOK\n"); return 0;
	}
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
