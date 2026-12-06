/* test_char_pool.c — the dancer's lit colours face by face against the real game's own packets.
 *
 * test_char_packets pairs the engine's polygons with the frame's packets by screen corners, which mispairs neighbouring
 * faces, so its colour check only reaches 80 % and cannot expose wrongly lit faces. This
 * test pairs within a node's own packets: each node of the dancer owns a run of its prim pool (WorkCel node + 0xf8 / 0xfc,
 * the runs contiguous, a node's ending where the next node's begins; its packet count equals the node's face count). The
 * engine renders player 2 (WorkCel 0x801aec98, FRIE, clip 60 keyframe 13 in the frozen battle RAM) alone; each drawn face
 * pairs with a packet of its node of the same kind whose corners match corner for corner within 3 px (a culled face's
 * packet holds an older frame), a composite's underlay with the gouraud primitive of its decal's packet, and each
 * corner's colour is compared with the packet's.
 * Both pool buffers are checked. BUST_TEST_VERBOSE=1 lists the corners off by more than 8, BUST_TEST_SEARCH=1 relights each
 * with the RAM's own matrices and lists the nodes' matrices and the records that reproduce it, BUST_TEST_KINDS=<node>
 * prints a node's face kinds against its pool's. Skips without the RAM (BUST_BATTLE_RAM).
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

#define WORKCEL 0x801aec98u
enum {
	NODES = 21,
	MAXF = 4096,
};

typedef struct { int n; bool tex; f32 x[4], y[4]; u8 c[4][3]; int slot, prim, part, culled, col[4], pkt, pair; } face;
static face eng[NODES][MAXF / 4], real[NODES][MAXF / 4];
static int neng[NODES], nreal[NODES];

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
	bool ok = e0 && e1 && bust_mesh_load(&act->mesh, e0, e0s) && bust_anim_load(&act->anim, e1, e1s);
	dfs_close(&ar);
	snprintf(act->code, sizeof act->code, "FRIE");
	act->node_map = bust_char_node_map("FRIE", &act->node_map_count);
	return ok;
}

/* The primitives of the packets from `a` up to `end` into `out` (a packet may hold several back to back). */
static int read_pool(bust_test_ram const *ram, u32 a, u32 end, face *out, int max)
{
	int n = 0;
	for (int guard = 0; guard < 4096; guard++) {
		if (a >= end || n >= max) {
			break;
		}
		u32 const w = bust_test_ram_u32(ram, a);
		u32 len = w >> 24, pos = 0;
		if (!len) {
			break;
		}
		while (pos < len && n < max) {
			u32 const pa = a + 4 * pos;
			u8 const code = bust_test_ram_u8(ram, pa + 7);
			if ((code & 0xe0) != 0x20) {
				break;
			}
			int const gour = code & 0x10, tex = code & 4, nv = (code & 8) ? 4 : 3;
			int const st = (gour ? 2 : 1) + (tex ? 1 : 0);
			face *const f = &out[n++];
			memset(f, 0, sizeof *f);
			f->pkt = (int)(a & 0xffffff);   /* the packet: a composite's underlay and decal share it */
			f->n = nv;
			f->tex = tex != 0;
			for (int k = 0; k < nv; k++) {
				static int const ring[4] = { 0, 1, 3, 2 };   /* a quad's packet corners are in strip order */
				int const pk = nv == 4 ? ring[k] : k;
				u32 const xy = bust_test_ram_u32(ram, pa + 8 + 4 * (u32)(st * pk));
				f->x[k] = (f32)(s16)(xy & 0xffff); f->y[k] = (f32)(s16)(xy >> 16);
				u32 const rgb = bust_test_ram_u32(ram, pa + 4 + (gour ? 4 * (u32)(st * pk) : 0));
				f->c[k][0] = (u8)rgb; f->c[k][1] = (u8)(rgb >> 8); f->c[k][2] = (u8)(rgb >> 16);
			}
			pos += (u32)(gour ? st * nv : 1 + (st - 1) * nv);
		}
		a += 4 * (len + 1);
	}
	return n;
}

/* BUST_TEST_SEARCH: a corner off by more than 8, relit with the RAM's own matrices (node + 0x4c, the block's colour matrix
 * and back colour) from its own shade record, and the shade records that reproduce the real colour (within 2) */
static void search(bust_test_ram const *const ram, bust_mesh const *const m, int const node, int const col, u8 const want[3])
{
	u32 const block = 0x801aec84u;
	s16 llm[3][3];
	bust_light L;
	memset(&L, 0, sizeof L);
	for (int i = 0; i < 9; i++) {
		llm[i / 3][i % 3] = (s16)bust_test_ram_u16(ram, WORKCEL + (u32)node * 0x100 + 0x4c + 2 * (u32)i);
		L.lcm[i / 3][i % 3] = (s16)bust_test_ram_u16(ram, block + 0x4420 + 2 * (u32)i);
	}
	u32 const bk = bust_test_ram_u32(ram, block + 0x4440);
	L.bk[0] = (u8)bk; L.bk[1] = (u8)(bk >> 8); L.bk[2] = (u8)(bk >> 16);
	u8 own[3];
	{
		s32 n[3]; u32 const c = bust_mesh_shade_colour(m, col); u8 const base[3] = { (u8)c, (u8)(c >> 8), (u8)(c >> 16) };
		bust_mesh_shade_raw(m, col, n);
		bust_light_ncd_sqr(llm, &L, n[0], n[1], n[2], bust_mesh_shade_sqr(m, col), base, own);
	}
	printf("      col %d: RAM-lit own record %02x%02x%02x, real %02x%02x%02x; nodes whose matrix fits it:", col, own[0], own[1], own[2], want[0], want[1], want[2]);
	for (int o = 0; o < NODES; o++) {
		s16 ol[3][3];
		for (int i = 0; i < 9; i++) {
			ol[i / 3][i % 3] = (s16)bust_test_ram_u16(ram, WORKCEL + (u32)o * 0x100 + 0x4c + 2 * (u32)i);
		}
		s32 nn[3]; u32 const c = bust_mesh_shade_colour(m, col); u8 base[3] = { (u8)c, (u8)(c >> 8), (u8)(c >> 16) }, out[3];
		bust_mesh_shade_raw(m, col, nn);
		bust_light_ncd_sqr(ol, &L, nn[0], nn[1], nn[2], bust_mesh_shade_sqr(m, col), base, out);
		int e = 0;
		for (int ch = 0; ch < 3; ch++) {
			int const d = abs((int)out[ch] - (int)want[ch]);
			if (d > e) {
				e = d;
			}
		}
		if (e <= 2) {
			printf(" %d", o);
		}
	}
	printf("; records that fit:");
	int hits = 0;
	for (int i = 0; i < m->shade_count && hits < 12; i++) {
		s32 n[3]; u32 const c = bust_mesh_shade_colour(m, i); u8 base[3] = { (u8)c, (u8)(c >> 8), (u8)(c >> 16) }, out[3];
		bust_mesh_shade_raw(m, i, n);
		bust_light_ncd_sqr(llm, &L, n[0], n[1], n[2], bust_mesh_shade_sqr(m, i), base, out);
		int e = 0;
		for (int ch = 0; ch < 3; ch++) {
			int d = abs((int)out[ch] - (int)want[ch]);
			if (d > e) {
				e = d;
			}
		}
		if (e <= 2) {
			printf(" %d", i); hits++;
		}
	}
	printf("\n");
}

int main(int const argc, char **const argv)
{
	{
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

	/* the scene of test_char_packets: both dancers posed as in the RAM, the RAM's view and lights; player 2 drawn alone */
	static bust_scene s;
	bust_scene_init(&s);
	for (int p = 0; p < 2; p++) {
		CHECK(load_dancer(a, &s.actors[p]), "player %d loads", p + 1);
		bust_actor_apply_clip(&s.actors[p], 60, 13);
		s.actors[p].texture = 999;
		s.light_on = bust_light_for_stage("FRIE", p, &s.light[p]);
	}
	s.actor_count = 2;
	s.actor_hidden[0] = true;
	s.light_enabled = true;
	s.player_pos[0] = v3(-860, 0, 236);
	s.player_pos[1] = v3(708, 0, 236);
	mat4 view = mat_identity();
	view.m[0][0] = 6150.0f / 4096.0f; view.m[1][1] = -1.0f; view.m[2][2] = -1.0f; view.m[1][3] = 752.0f; view.m[2][3] = 4000.0f;
	s.cam.view = view;
	s.projection.h = 384;

	bust_renderer *const r = bust_gfx_create(512, 240);
	FILE *const f = tmpfile();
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
	while (fgets(line, sizeof line, f)) {
		if (line[0] != 'P') {
			continue;
		}
		unsigned tex, row; int bl, nv, used = 0;
		char const *p = line + 2;
		if (sscanf(p, "%u %u %d %d%n", &tex, &row, &bl, &nv, &used) != 4 || nv < 3 || nv > 4) {
			continue;
		}
		p += used;
		face q;
		memset(&q, 0, sizeof q);
		q.n = nv;
		q.tex = tex != 0;
		for (int k = 0; k < nv; k++) {
			float x, y, u, v; unsigned rgb;
			if (sscanf(p, " %f %f %f %f %x%n", &x, &y, &u, &v, &rgb, &used) != 5) {
				break;
			}
			p += used;
			q.x[k] = x; q.y[k] = y;
			q.c[k][0] = (u8)(rgb >> 16); q.c[k][1] = (u8)(rgb >> 8); q.c[k][2] = (u8)rgb;
		}
		int depth, tag;
		if (sscanf(p, " %d %d %d %d %d %d %d %d %d %d", &depth, &q.culled, &tag, &q.slot, &q.prim, &q.part, &q.col[0], &q.col[1], &q.col[2],
			&q.col[3]) != 10) {
			continue;
		}
		int const node = tag - 100;
		if (node < 0 || node >= NODES || bl == 2 || neng[node] >= MAXF / 4) {
			continue;   /* the shadow (blend 2) is not a pool packet */
		}
		eng[node][neng[node]++] = q;
	}
	fclose(f);
	/* the engine emits a mesh's faces last first (scene.c emit_mesh, the ordering table's tie order); the greedy pairing below
	 * takes them in the mesh's face order, the pool's */
	for (int n = 0; n < NODES; n++) {
		for (int i = 0, j = neng[n] - 1; i < j; i++, j--) {
			face const t = eng[n][i]; eng[n][i] = eng[n][j]; eng[n][j] = t;
		}
	}

	/* the pools: node n's run ends where node n + 1's begins (the last node's: its own run, read to the end of its packets) */
	for (u32 buf = 0; buf < 2; buf++) {
	printf("  pool buffer %u (node + %#x)\n", buf, 0xf8 + 4 * buf);
		u32 pool[NODES + 1];
		for (int n = 0; n < NODES; n++) {
			pool[n] = bust_test_ram_u32(&ram, WORKCEL + (u32)n * 0x100 + 0xf8 + 4 * buf);
		}
		pool[NODES] = pool[NODES - 1] + 0x10000;
		int total = 0, ok = 0, worst = 0, compared_nodes = 0;
		for (int n = 0; n < NODES; n++) {
			nreal[n] = read_pool(&ram, pool[n], pool[n + 1], real[n], MAXF / 4);
			/* each engine face pairs with the node's packet of the same kind whose corners match corner for corner within 3 px (the
			 * pool's slot order is not the engine's emission order; a packet of a face culled this frame holds an older frame) */
			int node_ok = 0, node_total = 0, node_worst = 0, paired = 0;
			bool used[MAXF / 4] = { false };
			/* the decals and plain faces first; a composite's underlay (part 1) then takes the gouraud primitive of its decal's
			 * packet (the head's layers share corners, so a corner match alone mispairs them) */
			for (int i = 0; i < neng[n]; i++) {
				eng[n][i].pair = -1;
			}
			for (int pass = 0; pass < 2; pass++) {
				for (int i = 0; i < neng[n]; i++) {
					face *const e = &eng[n][i];
					face const *q = NULL;
					if ((e->part == 1) != (pass == 1)) {
						continue;
					}
					if (e->culled) {
						continue;   /* not drawn this frame: its packet holds an older frame's colours */
					}
					int decal_pkt = -1;
					if (e->part == 1) {
						for (int d = 0; d < neng[n]; d++) {
							if (eng[n][d].part == 0 && eng[n][d].slot == e->slot && eng[n][d].prim == e->prim && eng[n][d].pair >= 0) {
								decal_pkt = real[n][eng[n][d].pair].pkt;
							}
						}
					}
					if (e->part == 1 && decal_pkt < 0) {
						continue;
					}
					for (int j = 0; j < nreal[n]; j++) {
						if (q) {
							break;
						}
						face const *const c = &real[n][j];
						if (used[j] || c->n != e->n || c->tex != e->tex) {
							continue;
						}
						if (e->part == 1 && c->pkt != decal_pkt) {
							continue;
						}
						bool here = true;
						for (int k = 0; k < e->n; k++) {
							if (fabsf(e->x[k] - c->x[k]) + fabsf(e->y[k] - c->y[k]) > 3.0f) {
								here = false;
							}
						}
						if (here) {
							q = c; used[j] = true; e->pair = j;
						}
					}
					if (!q) {
						continue;
					}
					paired++;
					for (int k = 0; k < e->n; k++) {
						int err = 0;
						for (int ch = 0; ch < 3; ch++) {
							int const d = abs((int)e->c[k][ch] - (int)q->c[k][ch]);
							if (d > err) {
								err = d;
							}
						}
						node_total++;
						if (err <= 8) {
							node_ok++;
						}
						if (err > node_worst) {
							node_worst = err;
						}
						if (err > 8 && getenv("BUST_TEST_SEARCH") && e->col[k] >= 0) {
							search(&ram, &s.actors[1].mesh, n, e->col[k], q->c[k]);
						}
						if (err > 8 && getenv("BUST_TEST_VERBOSE")) {
							printf("    node %d face %d (slot %d prim %d part %d%s) corner %d: engine %02x%02x%02x real %02x%02x%02x\n", n, i,
								e->slot, e->prim, e->part, e->culled ? ", culled" : "", k, e->c[k][0], e->c[k][1], e->c[k][2], q->c[k][0], q->c[k][1], q->c[k][2]);
						}
					}
				}
			}
			if (getenv("BUST_TEST_KINDS") && atoi(getenv("BUST_TEST_KINDS")) == n) {
				printf("    engine:");
				for (int i = 0; i < neng[n] && i < 24; i++) {
					printf(" %d%s/s%d.%d.%d", eng[n][i].n, eng[n][i].tex ? "t" : "g", eng[n][i].slot, eng[n][i].prim, eng[n][i].part);
				}
				printf("\n    pool:  ");
				for (int i = 0; i < nreal[n] && i < 24; i++) {
					printf(" %d%s", real[n][i].n, real[n][i].tex ? "t" : "g");
				}
				printf("\n");
			}
			printf("  node %2d: engine %3d faces, pool %3d packets; %3d paired; corners within 8: %4d of %4d (worst %d)\n", n, neng[n],
				nreal[n], paired, node_ok, node_total, node_worst);
			if (paired) {
				compared_nodes++;
			}
			total += node_total; ok += node_ok;
			if (node_worst > worst) {
				worst = node_worst;
			}
		}
		printf("  all: %d of %d corners within 8 (worst %d); %d of %d nodes paired\n", ok, total, worst, compared_nodes, NODES);
		/* 90 % / 92 % on the two buffers once a record is lit by its own node's matrix, 83 % with the face's (the
		 * dark seams on FRIE's chest); the rest: nodes 13 / 14's pose (their own light matrices off by ~10 %) and the head's
		 * coincident faces paired with each other */
		CHECK(total > 1200 && ok * 100 >= total * 88, "buffer %u: corners within 8 of the real packet's: %d of %d", buf, ok, total);
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
