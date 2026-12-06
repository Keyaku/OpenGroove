/* test_char_packets.c — the dancers' polygons against the real frame's packets.
 *
 * The frozen battle RAM is a FRIE-vs-FRIE frame with both dancers at clip 60 (WAIT), keyframe 13, under the neutral view
 * (diag(6150, -4096, -4096) / 4096, T (0, 752, 4000)). The engine poses both dancers there, renders them alone, and its
 * polygons (BUST_POLY_DUMP's lines, character nodes tagged 100 + node) are matched by screen corners against the polygon
 * packets linked into the frame's ordering table (quads put back in ring order): at least 97% of the on-screen engine
 * polygons must sit on a real packet and 97% of the on-screen real packets of the dancers' prim pools on an engine polygon.
 * About 99% both ways, the leftovers near-edge-on faces the
 * pose's residual (up to 1.5 px, test_pose) tips past the cull; and of the tightly paired polygons (every corner within 2 px)
 * 85% of the corner colours within 8 of the real packet's, the rest neighbouring faces paired by mistake (checked
 * against the GTE's NCDS on the RAM's own light matrices). BUST_TEST_VERBOSE=1 / BUST_TEST_COLOURS=1 list them. Skips without
 * the RAM.
 */
#include <math.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/gfx/gfx.h"
#include "../src/model/light.h"
#include "../src/model/model.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { MAXP = 8192 };
/* Corner tolerance (city-block px): test_pose finds every body node within 1.6 px of the RAM's, on both axes, and the faces a few px across. */
#define TOL 6.0f
typedef struct { int n; f32 x[4], y[4]; u32 addr; int tag; unsigned tex; u8 c[4][3]; } quad;
static quad eng[MAXP], real[MAXP], culled_q[MAXP], shad[MAXP], rshad[MAXP];
static int neng, nreal, nculled, nshad, nrshad;

static bool on_screen(quad const *q)
{
	for (int k = 0; k < q->n; k++) {
		if (q->x[k] <= -30 || q->x[k] >= 542 || q->y[k] <= -30 || q->y[k] >= 270) {
			return false;
		}
	}
	f32 a = 0;
	for (int k = 0; k < q->n; k++) {
		int j = (k + 1) % q->n; a += q->x[k] * q->y[j] - q->x[j] * q->y[k];
	}
	/* Slivers (doubled area under 4 px) are not judged; BUST_TEST_MIN_AREA raises the floor to look at larger faces only. */
	char const *const e = getenv("BUST_TEST_MIN_AREA");
	return fabsf(a) >= (e ? (f32)atof(e) : 4.0f);
}

/* Every corner of `a` has a corner of `b` within `tol` (city-block). */
static bool covers(quad const *a, quad const *b, f32 const tol)
{
	for (int k = 0; k < a->n; k++) {
		bool hit = false;
		for (int j = 0; j < b->n && !hit; j++) {
			hit = fabsf(a->x[k] - b->x[j]) + fabsf(a->y[k] - b->y[j]) <= tol;
		}
		if (!hit) {
			return false;
		}
	}
	return true;
}

/* The same polygon: corner count, textured or not (a composite's underlay and decal share their corners), and corners. */
static bool same(quad const *e, quad const *const r)
{
	return e->n == r->n && (e->tex != 0) == (r->tex != 0) && covers(e, r, TOL) && covers(r, e, TOL);
}

static bool load_dancer(bust_assets *a, bust_actor *const act)
{
	size_t sz = 0;
	u8 const *cd = bust_assets_file(a, "PLAYER2/P_FRIEA2.DFS", &sz);
	dfs_archive ar;
	if (!cd || !dfs_open(&ar, cd, sz)) {
		return false;
	}
	u32 e0s = 0, e1s = 0;
	u8 const *e0 = dfs_entry_data(&ar, 0, &e0s), *e1 = dfs_entry_data(&ar, 1, &e1s);
	bool const ok = e0 && e1 && bust_mesh_load(&act->mesh, e0, e0s) && bust_anim_load(&act->anim, e1, e1s);
	dfs_close(&ar);
	snprintf(act->code, sizeof act->code, "FRIE");
	act->node_map = bust_char_node_map("FRIE", &act->node_map_count);
	return ok;
}

int main(int const argc, char **const argv)
{
	{
		/* the dancers' files and scales are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	bust_test_ram ram;
	if (!bust_test_ram_load(&ram)) {
		printf("no battle RAM; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}

	static bust_scene s;
	bust_scene_init(&s);
	for (int p = 0; p < 2; p++) {
		CHECK(load_dancer(a, &s.actors[p]), "player %d loads", p + 1);
		bust_actor_apply_clip(&s.actors[p], 60, 13);
		s.actors[p].texture = 999;   /* never uploaded (the renderer skips it): only marks the dump's textured polygons */
		s.light_on = bust_light_for_stage("FRIE", p, &s.light[p]);
	}
	s.actor_count = 2;
	s.light_enabled = true;
	/* A_XFORM_T in this RAM; node 0 adds root x scale / 256 (A_POS (-855, 765, 295) / (713, 765, 295)) */
	s.player_pos[0] = v3(-860, 0, 236);
	s.player_pos[1] = v3(708, 0, 236);
	mat4 view = mat_identity();
	view.m[0][0] = 6150.0f / 4096.0f; view.m[1][1] = -1.0f; view.m[2][2] = -1.0f; view.m[1][3] = 752.0f; view.m[2][3] = 4000.0f;
	s.cam.view = view;
	s.cam.eye = v3(0, 752, 4000);   /* the RAM's eye: render_driver draws no shadow with it at or below the floor (0x800315bc) */
	s.projection.h = 384;
	s.shadow_on = true;   /* the light direction *0x800693c0 in this RAM */
	s.shadow_dir[0] = -2922; s.shadow_dir[1] = 2106; s.shadow_dir[2] = 1952;

	if (getenv("BUST_TEST_LLM")) {
		static u32 const wcs[2] = { 0x80134b68u, 0x801aec98u };
		for (int p = 0; p < 2; p++) {
			s16 llm[BUST_MAX_NODES][3][3];
			bust_actor_node_lights(&s.actors[p], &s.light[p], llm);
			printf("  player %d LLM max error per node:", p + 1);
			for (int n = 0; n < 21; n++) {
				int e = 0;
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 3; j++) {
						int d = abs((int)llm[n][i][j] - (int)(s16)bust_test_ram_u16(&ram, wcs[p] + (u32)n * 0x100 + 0x4c + 2 * (u32)(3 * i + j)));
						if (d > e) {
							e = d;
						}
					}
				}
				printf(" %d", e);
			}
			printf("\n");
		}
	}
	bust_renderer *const r = bust_gfx_create(512, 240);
	FILE *f = tmpfile();
	CHECK(r && f, "renderer and dump file");
	if (!r || !f) {
		return 1;
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_poly_dump = f;
	bust_scene_render(&s, r);
	bust_gfx_poly_dump = NULL;
	bust_gfx_end(r);
	rewind(f);
	char line[1024];
	while (fgets(line, sizeof line, f) && neng < MAXP) {
		if (line[0] != 'P') {
			continue;
		}
		unsigned tex, row; int bl, nv;
		char const *p = line + 2;
		int used = 0;
		if (sscanf(p, "%u %u %d %d%n", &tex, &row, &bl, &nv, &used) != 4 || nv < 3 || nv > 4) {
			continue;
		}
		p += used;
		quad q = { nv, { 0 }, { 0 }, 0, 0, tex, { { 0 } } };
		for (int k = 0; k < nv; k++) {
			float x, y, u, v; unsigned rgb;
			if (sscanf(p, " %f %f %f %f %x%n", &x, &y, &u, &v, &rgb, &used) != 5) {
				break;
			}
			p += used;
			q.x[k] = x; q.y[k] = y;
			q.c[k][0] = (u8)(rgb >> 16); q.c[k][1] = (u8)(rgb >> 8); q.c[k][2] = (u8)rgb;
		}
		int depth, culled, tag;
		if (sscanf(p, " %d %d %d", &depth, &culled, &tag) == 3 && tag >= 200 && tag < 300 && bl == 2 && tex == 0 && nshad < MAXP) {
			q.tag = tag;
			shad[nshad++] = q;
		} else if (sscanf(p, " %d %d %d", &depth, &culled, &tag) == 3 && tag >= 100) {
			q.tag = tag;
			if (!culled && on_screen(&q)) {
				eng[neng++] = q;
			} else if (culled && nculled < MAXP) {
				culled_q[nculled++] = q;
			}
		}
	}
	fclose(f);

	/* The dancers' prim pools (WorkCel node + 0xf8 / + 0xfc), for the reverse direction. */
	static u32 const workcel[2] = { 0x80134b68u, 0x801aec98u };
	u32 lo[2 * 21 * 2], hi[2 * 21 * 2];
	int npool = 0;
	for (int p = 0; p < 2; p++) {
		for (int n = 0; n < 21; n++) {
			for (int b = 0; b < 2; b++) {
				u32 const pool = bust_test_ram_u32(&ram, workcel[p] + (u32)n * 0x100 + 0xf8 + 4 * (u32)b);
				if (!bust_test_ram_has(&ram, pool, 4)) {
					continue;
				}
				lo[npool] = pool; hi[npool] = pool + 0x2000; npool++;
			}
		}
	}

	int best_hits = -1, best_real_hits = 0, best_real_total = 0, col_ok0 = 0, col_n0 = 0;
	for (int o = 0; o < 2; o++) {
		u32 const ot = o ? 0x80071528u : 0x8006b528u;
		nreal = 0;
		u32 at = ot + 4 * 0xfff;
		for (int steps = 0; steps < 300000; steps++) {
			if (nreal >= MAXP) {
				break;
			}
			u32 const w = bust_test_ram_u32(&ram, at);
			if (w >> 24) {
				/* a packet may hold several primitives back to back (a composite pair: the G3 / G4 underlay, then the GT3 / GT4 decal) */
				u32 len = w >> 24, pos = 0;
				while (pos < len && nreal < MAXP) {
					u32 const pa = at + 4 * pos;   /* the primitive's first word is at pa + 4 */
					u8 const code = bust_test_ram_u8(&ram, pa + 7);
					if ((code & 0xe0) != 0x20) {
						break;
					}
					int const gour = code & 0x10, tex = code & 4, n = (code & 8) ? 4 : 3;
					int const st = (gour ? 2 : 1) + (tex ? 1 : 0);
					quad q = { n, { 0 }, { 0 }, at, 0, tex ? 1u : 0u, { { 0 } } };
					for (int k = 0; k < n; k++) {
						/* a quad's packet corners are in strip order: corner k of the ring is packet corner (0, 1, 3, 2)[k] */
						static int const ring[4] = { 0, 1, 3, 2 };
						int const pk = n == 4 ? ring[k] : k;
						u32 const xy = bust_test_ram_u32(&ram, pa + 8 + 4 * (u32)(st * pk));
						q.x[k] = (f32)(s16)(xy & 0xffff); q.y[k] = (f32)(s16)(xy >> 16);
						u32 const rgb = bust_test_ram_u32(&ram, pa + 4 + (gour ? 4 * (u32)(st * pk) : 0));
						q.c[k][0] = (u8)rgb; q.c[k][1] = (u8)(rgb >> 8); q.c[k][2] = (u8)(rgb >> 16);
					}
					if (on_screen(&q)) {
						real[nreal++] = q;
					}
					if (!gour && !tex && (bust_test_ram_u32(&ram, pa + 4) & 0xffffff) == 0x303030 && o == 0 && nrshad < MAXP) {
						rshad[nrshad++] = q;
					}
					pos += (u32)(gour ? st * n : 1 + (st - 1) * n);
					if (!gour) {
						pos = len;   /* flat primitives are not paired */
					}
				}
			}
			u32 const nxt = w & 0xffffff;
			if (nxt == 0 || nxt == 0xffffff) {
				break;
			}
			at = 0x80000000u | nxt;
		}
		int hits = 0;
		int miss_tag[256] = { 0 }, miss_tex[2] = { 0 }, miss_side[2] = { 0 };
		int col_n = 0, col_ok = 0, col_worst = 0;
		for (int i = 0; i < neng; i++) {
			bool hit = false;
			for (int j = 0; j < nreal; j++) {
				if (hit) {
					break;
				}
				hit = same(&eng[i], &real[j]);
			}
			if (hit) {
				hits++;
				/* the colours, corner by corner (the nearest real corner), for the packets that carry them */
				for (int j = 0; j < nreal; j++) {
					/* colours only for a tight pair (every corner within 2 px): small faces lie within the position tolerance of
					 * their neighbours */
					if (!(same(&eng[i], &real[j]) && covers(&eng[i], &real[j], 2.0f) && covers(&real[j], &eng[i], 2.0f))) {
						continue;
					}
					for (int k = 0; k < eng[i].n; k++) {
						int bk = 0; f32 bd = 1e9f;
						for (int m = 0; m < real[j].n; m++) {
							f32 const d = fabsf(real[j].x[m] - eng[i].x[k]) + fabsf(real[j].y[m] - eng[i].y[k]);
							if (d < bd) {
								bd = d; bk = m;
							}
						}
						int err = 0;
						for (int ch = 0; ch < 3; ch++) {
							int const e = abs((int)eng[i].c[k][ch] - (int)real[j].c[bk][ch]);
							if (e > err) {
								err = e;
							}
						}
						col_n++;
						if (err <= 8) {
							col_ok++;
						} else if (getenv("BUST_TEST_COLOURS") && col_n - col_ok <= 24) {
							printf("    node %d n %d corner %d at (%.0f,%.0f): engine %02x%02x%02x real %02x%02x%02x (code %#x)\n", eng[i].tag - 100, eng[i].n, k, eng[i].x[k], eng[i].y[k],
								eng[i].c[k][0], eng[i].c[k][1], eng[i].c[k][2], real[j].c[bk][0], real[j].c[bk][1], real[j].c[bk][2],
								bust_test_ram_u8(&ram, real[j].addr + 7));
						}
						if (err > col_worst) {
							col_worst = err;
						}
					}
					break;
				}
			} else {
				miss_tag[eng[i].tag & 0xff]++; miss_tex[eng[i].tex != 0]++; miss_side[eng[i].x[0] >= 256.0f]++;
				if (getenv("BUST_TEST_AREAS")) {
					f32 ar = 0;
					for (int k = 0; k < eng[i].n; k++) {
						int j = (k + 1) % eng[i].n; ar += eng[i].x[k] * eng[i].y[j] - eng[i].x[j] * eng[i].y[k];
					}
					printf("    area %.0f n %d node %d\n", ar, eng[i].n, eng[i].tag - 100);
				}
				if (getenv("BUST_TEST_VERBOSE") && miss_tex[0] + miss_tex[1] <= 6) {
					/* the nearest real packet by its first corner */
					int bj = -1; f32 bd = 1e9f;
					for (int j = 0; j < nreal; j++) {
						f32 const d = fabsf(real[j].x[0] - eng[i].x[0]) + fabsf(real[j].y[0] - eng[i].y[0]);
						if (d < bd) {
							bd = d; bj = j;
						}
					}
					printf("    node %d n %d:", eng[i].tag - 100, eng[i].n);
					for (int k = 0; k < eng[i].n; k++) {
						printf(" (%.0f,%.0f)", eng[i].x[k], eng[i].y[k]);
					}
					if (bj >= 0) {
						printf("  | nearest real n %d:", real[bj].n);
						for (int k = 0; k < real[bj].n; k++) {
							printf(" (%.0f,%.0f)", real[bj].x[k], real[bj].y[k]);
						}
					}
					printf("\n");
				}
			}
		}
		if (getenv("BUST_TEST_VERBOSE")) {
			printf("  unmatched engine polygons: untextured %d, textured %d, left %d, right %d; by node:", miss_tex[0], miss_tex[1], miss_side[0], miss_side[1]);
			for (int t = 0; t < 256; t++) {
				if (miss_tag[t]) {
					printf(" %d:%d", t - 100, miss_tag[t]);
				}
			}
			printf("\n");
		}
		int rt = 0, rh = 0;
		for (int j = 0; j < nreal; j++) {
			bool mine = false;
			for (int k = 0; k < npool; k++) {
				if (mine) {
					break;
				}
				mine = real[j].addr >= lo[k] && real[j].addr < hi[k];
			}
			if (!mine) {
				continue;
			}
			rt++;
			bool hit = false;
			for (int i = 0; i < neng; i++) {
				if (hit) {
					break;
				}
				hit = same(&eng[i], &real[j]);
			}
			if (hit) {
				rh++;
			} else if (getenv("BUST_TEST_VERBOSE")) {
				int bi = -1; f32 bd = 1e9f;
				for (int i = 0; i < neng; i++) {
					f32 d = fabsf(real[j].x[0] - eng[i].x[0]) + fabsf(real[j].y[0] - eng[i].y[0]);
					if (d < bd) {
						bd = d; bi = i;
					}
				}
				bool in_culled = false;
				for (int i = 0; i < nculled; i++) {
					if (in_culled) {
						break;
					}
					in_culled = same(&culled_q[i], &real[j]);
				}
				printf("    real %#x code %#x n %d%s:", real[j].addr, bust_test_ram_u8(&ram, real[j].addr + 7), real[j].n, in_culled ? " (the engine culls it)" : "");
				for (int k = 0; k < real[j].n; k++) {
					printf(" (%.0f,%.0f)", real[j].x[k], real[j].y[k]);
				}
				if (bi >= 0) {
					printf("  | nearest engine node %d n %d:", eng[bi].tag - 100, eng[bi].n);
					for (int k = 0; k < eng[bi].n; k++) {
						printf(" (%.0f,%.0f)", eng[bi].x[k], eng[bi].y[k]);
					}
				}
				printf("\n");
			}
		}
		printf("  OT %#x: %d of %d engine polygons on a real packet; %d of %d real dancer packets on an engine polygon\n", ot, hits,
			neng, rh, rt);
		printf("    colours: %d of %d corners within 8 of the real packet's (worst %d)\n", col_ok, col_n, col_worst);
		if (hits > best_hits) {
			col_ok0 = col_ok; col_n0 = col_n;
		}
		if (hits > best_hits) {
			best_hits = hits; best_real_hits = rh; best_real_total = rt;
		}
	}
	{
		/* the planar shadows: flat 0x303030 subtractive polygons */
		int sh = 0, rs = 0;
		f32 const stol = getenv("BUST_TEST_STOL") ? (f32)atof(getenv("BUST_TEST_STOL")) : TOL;
		for (int i = 0; i < nshad; i++) {
			for (int j = 0; j < nrshad; j++) {
				if (shad[i].n == rshad[j].n && covers(&shad[i], &rshad[j], stol) && covers(&rshad[j], &shad[i], stol)) {
					sh++; break;
				}
			}
		}
		for (int j = 0; j < nrshad; j++) {
			for (int i = 0; i < nshad; i++) {
				if (shad[i].n == rshad[j].n && covers(&shad[i], &rshad[j], stol) && covers(&rshad[j], &shad[i], stol)) {
					rs++; break;
				}
			}
		}
		for (int side = 0; side < 2; side++) {
			double ex = 0, ey = 0, rx = 0, ry = 0; int en = 0, rn = 0;
			for (int i = 0; i < nshad; i++) {
				if ((shad[i].x[0] >= 256) == side) {
					for (int k = 0; k < shad[i].n; k++) {
						ex += shad[i].x[k]; ey += shad[i].y[k]; en++;
					}
				}
			}
			for (int j = 0; j < nrshad; j++) {
				if ((rshad[j].x[0] >= 256) == side) {
					for (int k = 0; k < rshad[j].n; k++) {
						rx += rshad[j].x[k]; ry += rshad[j].y[k]; rn++;
					}
				}
			}
			if (en && rn) {
				printf("  shadow side %d: engine centroid (%.1f, %.1f) real (%.1f, %.1f)\n", side, ex / en, ey / en, rx / rn, ry / rn);
			}
		}
		if (getenv("BUST_TEST_PIECES")) {
			for (int piece = 200; piece < 230; piece++) {
				int tot = 0, hit = 0; f32 worst = 0;
				for (int i = 0; i < nshad; i++) {
					if (shad[i].tag != piece) {
						continue;
					}
					tot++;
					f32 best = 1e9f;
					for (int j = 0; j < nrshad; j++) {
						if (rshad[j].n != shad[i].n) {
							continue;
						}
						f32 d = 0;
						for (int k = 0; k < shad[i].n; k++) {
							f32 bk = 1e9f;
							for (int q = 0; q < rshad[j].n; q++) {
								f32 const e = fabsf(shad[i].x[k] - rshad[j].x[q]) + fabsf(shad[i].y[k] - rshad[j].y[q]);
								if (e < bk) {
									bk = e;
								}
							}
							if (bk > d) {
								d = bk;
							}
						}
						if (d < best) {
							best = d;
						}
					}
					if (best <= TOL) {
						hit++;
					}
					if (best > worst) {
						worst = best;
					}
				}
				if (tot) {
					printf("    piece %d: %d polygons, %d within %g px, worst %.1f\n", piece - 200, tot, hit, (double)TOL, (double)worst);
				}
			}
		}
		printf("  shadows: %d of %d engine polygons on a real one, %d of %d real on an engine one\n", sh, nshad, rs, nrshad);
		/* shadow_node_draw's corners (a triangle bytes 1..3, a quad 3 0 2 1) */
		CHECK(sh >= nshad * 9 / 10 && rs >= nrshad * 95 / 100, "the shadow polygons on the real ones: %d of %d, %d of %d", sh, nshad, rs, nrshad);
		if (getenv("BUST_TEST_VERBOSE")) {
			for (int i = 0; i < 4 && i < nshad; i++) {
				printf("    eng");
				for (int k = 0; k < shad[i].n; k++) {
					printf(" (%.0f,%.0f)", shad[i].x[k], shad[i].y[k]);
				}
				printf("\n");
			}
			for (int j = 0; j < 4 && j < nrshad; j++) {
				printf("    real");
				for (int k = 0; k < rshad[j].n; k++) {
					printf(" (%.0f,%.0f)", rshad[j].x[k], rshad[j].y[k]);
				}
				printf("\n");
			}
		}
	}
	CHECK(neng > 500 || getenv("BUST_TEST_MIN_AREA"), "the dancers draw (%d on-screen polygons)", neng);
	CHECK(best_hits >= neng * 97 / 100, "engine polygons on a real packet: %d of %d", best_hits, neng);
	CHECK(best_real_hits >= best_real_total * 97 / 100, "real dancer packets on an engine polygon: %d of %d", best_real_hits, best_real_total);
	/* The lit colours (NCDS per corner, model/light.h) of the tightly paired polygons; the rest are neighbours within 2 px. */
	CHECK(col_ok0 >= col_n0 * 80 / 100, "corner colours within 8 of the real packet's: %d of %d", col_ok0, col_n0);

	bust_gfx_destroy(r);
	bust_scene_free(&s);
	bust_assets_close(a);
	blob_free(&ram.b);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
