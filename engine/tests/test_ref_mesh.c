/* test_ref_mesh.c — the engine's mesh face list against the validated Python extractors.
 *
 * tools/ref/mesh_ref.py dumps, from tools/mesh/extract_char_mesh.py and tools/stage/extract_stage_mesh.py, every
 * character's (costume A) and every stage's rest-pose faces into proprietary/re/ref/mesh/<name>.txt: the node world
 * matrices, the stage TIM list, and per face the resolved world-space corners, the final UVs, the texture, CLUT row,
 * blend and colour source. This loads the same assets through the engine's own loaders and the face list its renderer
 * draws (model.h bust_mesh_faces, which scene.c's emit_mesh projects), and compares them: positions within 0.5,
 * everything else exactly. No reference directory: skipped (the files are asset-derived and never committed).
 */
#include <math.h>

#include "../src/app/battle_setup.h"
#include "../src/model/stage.h"
#include "testutil.h"

static int failures;

typedef struct {
	int node, slot, prim, part, nv, tex, row, abr, ckind;
	int c[4];
	f32 p[4][3];
	int u[4], v[4];
} ref_face;

typedef struct {
	ref_face *f;
	int n, cap;
} face_list;

static void push(face_list *const l, ref_face const *const f)
{
	if (l->n == l->cap) {
		l->cap = l->cap ? l->cap * 2 : 1024;
		l->f = realloc(l->f, (size_t)l->cap * sizeof(*l->f));
	}
	l->f[l->n++] = *f;
}

static long key_of(ref_face const *const f) { return (((long)f->node * 256 + f->slot) * 65536 + f->prim) * 2 + f->part; }

static int cmp_face(void const *const a, void const *const b)
{
	long const ka = key_of((ref_face const *)a), kb = key_of((ref_face const *)b);
	return ka < kb ? -1 : ka > kb;
}

/* The engine's face, in the reference's terms. */
typedef struct {
	face_list *out;
	int atlas;   /* characters: the atlas's archive entry */
	bust_mesh const *mesh;
	int instance_faces;   /* faces of type-2 instance nodes: the Python reference does not draw them (counted apart) */
	int instance_want;    /* their sources' face count, one per instance */
} collect_ctx;

static void collect(bust_mesh_face const *f, void *const user)
{
	collect_ctx *c = (collect_ctx *)user;
	if (c->mesh && c->mesh->nodes[f->node].type == 2) {
		c->instance_faces++; return;
	}
	ref_face r;
	memset(&r, 0, sizeof r);
	r.node = f->node;
	r.slot = f->slot;
	r.prim = f->prim;
	r.part = f->part;
	r.nv = f->nverts;
	r.tex = !f->textured ? -1 : c->atlas >= 0 ? c->atlas : f->tim;
	r.row = f->textured ? (int)f->clut_row : 0;
	r.abr = f->abr;
	r.ckind = (int)f->colour;
	for (int k = 0; k < 4; k++) {
		if (f->colour == BUST_FACE_RGB) {
			r.c[k] = k < 3 ? f->rgb[k] : 0;
		} else {
			r.c[k] = k < f->nverts ? f->col[k] : 0;
		}
		if (k >= f->nverts) {
			continue;
		}
		r.p[k][0] = f->pos[k].x;
		r.p[k][1] = f->pos[k].y;
		r.p[k][2] = f->pos[k].z;
		r.u[k] = f->textured ? (int)lroundf(f->u[k]) : 0;
		r.v[k] = f->textured ? (int)lroundf(f->v[k]) : 0;
		if (f->textured && (f->u[k] != (f32)r.u[k] || f->v[k] != (f32)r.v[k])) {
			r.u[k] = 0x7fff;   /* not a whole texel */
		}
	}
	push(c->out, &r);
}

static void print_face(char const *const tag, ref_face const *f)
{
	printf("    %s node %d slot %#x prim %d part %d: nv %d tex %d row %d abr %d ckind %d c %d %d %d %d\n", tag, f->node,
		f->slot, f->prim, f->part, f->nv, f->tex, f->row, f->abr, f->ckind, f->c[0], f->c[1], f->c[2], f->c[3]);
	for (int k = 0; k < f->nv; k++) {
		printf("      corner %d: (%.2f, %.2f, %.2f) uv (%d, %d)\n", k, f->p[k][0], f->p[k][1], f->p[k][2], f->u[k], f->v[k]);
	}
}

/* Field-by-field: 0 when they agree, else a short reason. */
static char const *diff(ref_face const *const a, ref_face const *const b)
{
	if (a->nv != b->nv) {
		return "corner count";
	}
	for (int k = 0; k < a->nv; k++) {
		for (int i = 0; i < 3; i++) {
			if (fabsf(a->p[k][i] - b->p[k][i]) > 0.5f) {
				return "position";
			}
		}
	}
	if (a->tex != b->tex) {
		return "texture";
	}
	if (a->tex >= 0) {
		for (int k = 0; k < a->nv; k++) {
			if (a->u[k] != b->u[k] || a->v[k] != b->v[k]) {
				return "uv";
			}
		}
		if (a->row != b->row) {
			return "clut row";
		}
	}
	if (a->abr != b->abr) {
		return "blend";
	}
	if (a->ckind != b->ckind) {
		return "colour kind";
	}
	for (int k = 0; k < (a->ckind == 2 ? 3 : a->nv); k++) {
		if (a->c[k] != b->c[k]) {
			return "colour source";
		}
	}
	return NULL;
}

/* One asset: the reference file against the engine's mesh. `stage` is NULL for a character. */
static int check_asset(char const *const name, FILE *const fp, bust_mesh const *m, bust_stage const *stage, int atlas)
{
	face_list ref = { 0 }, eng = { 0 };
	int bad_nodes = 0, bad_tims = 0, nnodes = 0;
	char line[1024];
	while (fgets(line, sizeof line, fp)) {
		if (line[0] == 'N') {
			int node, type, state, parent;
			f32 w[12];
			int const got = sscanf(line, "N %d %d %d %d %f %f %f %f %f %f %f %f %f %f %f %f", &node, &type, &state, &parent,
				&w[0], &w[1], &w[2], &w[3], &w[4], &w[5], &w[6], &w[7], &w[8], &w[9], &w[10], &w[11]);
			if (got != 16 || node < 0 || node >= m->node_count) {
				bad_nodes++; continue;
			}
			nnodes++;
			bust_node const *const nd = &m->nodes[node];
			bool ok = nd->type == type && (int)nd->state_off == state && nd->parent == parent;
			for (int i = 0; i < 3; i++) {
				if (!ok) {
					break;
				}
				for (int j = 0; j < 4; j++) {
					if (!ok) {
						break;
					}
					ok = fabsf(nd->world.m[i][j] - w[i * 4 + j]) <= (j == 3 ? 0.5f : 0.001f);
				}
			}
			if (!ok) {
				if (bad_nodes < 3) {
					printf("  %s node %d: engine type %d state %#x parent %d T (%.1f %.1f %.1f) R0 (%.4f %.4f %.4f); ref type %d "
						"state %#x parent %d T (%.1f %.1f %.1f) R0 (%.4f %.4f %.4f)\n", name, node, nd->type, nd->state_off,
						nd->parent, nd->world.m[0][3], nd->world.m[1][3], nd->world.m[2][3], nd->world.m[0][0],
						nd->world.m[0][1], nd->world.m[0][2], type, state, parent, w[3], w[7], w[11], w[0], w[1], w[2]);
				}
				bad_nodes++;
			}
		} else if (line[0] == 'T') {
			int k, res, u0, v0;
			if (sscanf(line, "T %d %d %d %d", &k, &res, &u0, &v0) != 4) {
				continue;
			}
			if (!stage || k >= stage->tim_count || (int)stage->tims[k].res_index != res || stage->tim_uv0[k][0] != u0 ||
				stage->tim_uv0[k][1] != v0) {
				printf("  %s TIM %d: engine res %d uv0 (%d, %d), ref res %d uv0 (%d, %d)\n", name, k,
					stage && k < stage->tim_count ? (int)stage->tims[k].res_index : -1, stage && k < stage->tim_count ? stage->tim_uv0[k][0] : 0,
					stage && k < stage->tim_count ? stage->tim_uv0[k][1] : 0, res, u0, v0);
				bad_tims++;
			}
		} else if (line[0] == 'F') {
			ref_face f;
			memset(&f, 0, sizeof f);
			char const *s = line + 1;
			int *const ints[] = { &f.node, &f.slot, &f.prim, &f.part, &f.nv, &f.tex, &f.row, &f.abr, &f.ckind, &f.c[0], &f.c[1], &f.c[2], &f.c[3] };
			bool ok = true;
			for (size_t i = 0; i < sizeof ints / sizeof ints[0]; i++) {
				if (!ok) {
					break;
				}
				char *e;
				*ints[i] = (int)strtol(s, &e, 0);
				ok = e != s;
				s = e;
			}
			for (int k = 0; k < 4; k++) {
				if (!ok) {
					break;
				}
				for (int i = 0; i < 3; i++) {
					if (!ok) {
						break;
					}
					char *e;
					f.p[k][i] = strtof(s, &e);
					ok = e != s;
					s = e;
				}
			}
			for (int k = 0; k < 4; k++) {
				if (!ok) {
					break;
				}
				char *e;
				f.u[k] = (int)strtol(s, &e, 10);
				s = e;
				f.v[k] = (int)strtol(s, &e, 10);
				ok = e != s;
				s = e;
			}
			if (ok) {
				push(&ref, &f);
			}
		}
	}

	mat4 pose[BUST_MAX_NODES];
	for (int n = 0; n < m->node_count; n++) {
		pose[n] = m->nodes[n].world;
	}
	bust_face_texmap tm;
	if (stage) {
		bust_stage_face_texmap(stage, &tm);
	} else {
		memset(&tm, 0, sizeof tm); tm.is_stage = false;
	}
	collect_ctx cc = { &eng, stage ? -1 : atlas, m, 0, 0 };
	bust_mesh_faces(m, pose, &tm, NULL, collect, &cc);
	for (int n = 0; n < m->node_count; n++) {
		if (m->nodes[n].type != 2) {
			continue;
		}
		int const src = m->nodes[n].instance;
		for (int k = 0; k < eng.n; k++) {
			if (eng.f[k].node == src) {
				cc.instance_want++;
			}
		}
	}
	if (cc.instance_faces || cc.instance_want) {
		printf("  %s: %d instance faces (their sources have %d)\n", name, cc.instance_faces, cc.instance_want);
		if (cc.instance_faces != cc.instance_want) {
			bad_nodes++;
		}
	}

	qsort(ref.f, (size_t)ref.n, sizeof(ref_face), cmp_face);
	qsort(eng.f, (size_t)eng.n, sizeof(ref_face), cmp_face);
	int i = 0, j = 0, missing = 0, extra = 0, mism = 0, shown = 0;
	while (i < ref.n || j < eng.n) {
		long const kr = i < ref.n ? key_of(&ref.f[i]) : 0x7fffffffffffL, ke = j < eng.n ? key_of(&eng.f[j]) : 0x7fffffffffffL;
		if (kr < ke) {
			if (shown++ < 4) {
				printf("  %s: missing from the engine\n", name); print_face("ref", &ref.f[i]);
			}
			missing++;
			i++;
		} else if (ke < kr) {
			if (shown++ < 4) {
				printf("  %s: extra in the engine\n", name); print_face("engine", &eng.f[j]);
			}
			extra++;
			j++;
		} else {
			char const *const why = diff(&ref.f[i], &eng.f[j]);
			if (why) {
				if (shown++ < 4) {
					printf("  %s: %s differs\n", name, why);
					print_face("ref", &ref.f[i]);
					print_face("engine", &eng.f[j]);
				}
				mism++;
			}
			i++;
			j++;
		}
	}
	int bad = missing + extra + mism + bad_nodes + bad_tims;
	printf("%-12s %5d ref faces, %5d engine: %d mismatched, %d missing, %d extra; %d nodes (%d bad), %d bad TIMs\n", name,
		ref.n, eng.n, mism, missing, extra, nnodes, bad_nodes, bad_tims);
	if (ref.n == 0) {
		bad++;
	}
	free(ref.f);
	free(eng.f);
	return bad;
}

int main(int const argc, char **const argv)
{
	char const *const disc = argc > 1 ? argv[1] : ".";
	char root[1024], dir[1200];
	char const *const env = getenv("BUST_REF_MESH");
	if (env && *env) {
		snprintf(dir, sizeof dir, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(dir, sizeof dir, "%s/proprietary/re/ref/mesh", root);
	} else {
		dir[0] = 0;
	}
	struct stat st;
	if (!dir[0] || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
		printf("no reference (run tools/ref/mesh_ref.py); skipped\nOK\n");
		return 0;
	}
	{   /* the references without a disc tree (test-nodata on a machine that has them): nothing to compare */
		char cnf[1100];
		snprintf(cnf, sizeof cnf, "%s/SYSTEM.CNF", disc);
		if (stat(cnf, &st) != 0) {
			printf("no disc tree at %s; skipped\nOK\n", disc); return 0;
		}
	}
	bust_assets *const a = bust_assets_open(disc);
	if (!a) {
		printf("no disc\n"); return 1;
	}

	static char const *chars[] = { "HEAT", "STRI", "FRIE", "GAS_", "KERY", "HAM_", "SHOP", "KITY", "HIRO", "PINK", "KAPO",
		"ROBO", "PET_", "SYOW" };
	static char const *stages[] = { "HEAT", "STRI", "FRIE", "HAM", "KERY", "SYOW", "PINK", "KITY", "HIRO", "GAS", "KAPO", "ROBO" };
	int assets = 0;
	for (size_t c = 0; c < sizeof chars / sizeof chars[0]; c++) {
		char name[32], path[1300], code[8];
		snprintf(code, sizeof code, "%s", chars[c]);
		char *const us = strchr(code, '_');
		if (us) {
			*us = 0;
		}
		snprintf(name, sizeof name, "char_%s", code);
		snprintf(path, sizeof path, "%s/%s.txt", dir, name);
		FILE *const fp = fopen(path, "r");
		if (!fp) {
			printf("%-12s no reference, skipped\n", name); continue;
		}
		char dfs[64];
		snprintf(dfs, sizeof dfs, "PLAYER2/P_%sA2.DFS", chars[c]);
		bust_archive *ar = bust_assets_archive(a, dfs);
		size_t e0s = 0;
		u8 const *e0 = ar ? bust_archive_raw(ar, 0, &e0s) : NULL;
		bust_mesh m;
		if (!e0 || !bust_mesh_load(&m, e0, e0s)) {
			printf("FAIL: %s: no mesh\n", name);
			failures++;
			fclose(fp);
			continue;
		}
		snprintf(dfs, sizeof dfs, "PLAYER1E/P_%sA1.DFS", chars[c]);
		int const atlas = bust_char_atlas_entry(bust_assets_archive(a, dfs));
		if (check_asset(name, fp, &m, NULL, atlas)) {
			failures++;
		}
		assets++;
		bust_mesh_free(&m);
		fclose(fp);
	}
	for (size_t s = 0; s < sizeof stages / sizeof stages[0]; s++) {
		char name[32], path[1300];
		snprintf(name, sizeof name, "stage_%s", stages[s]);
		snprintf(path, sizeof path, "%s/%s.txt", dir, name);
		FILE *const fp = fopen(path, "r");
		if (!fp) {
			printf("%-12s no reference, skipped\n", name); continue;
		}
		bust_archive *const ar = bust_assets_archive(a, bust_assets_stage_path(a, stages[s]));
		static bust_stage stg;
		if (!ar || !bust_stage_load(&stg, ar)) {
			printf("FAIL: %s: no stage\n", name);
			failures++;
			fclose(fp);
			continue;
		}
		if (check_asset(name, fp, &stg.mesh, &stg, -1)) {
			failures++;
		}
		assets++;
		bust_stage_free(&stg);
		fclose(fp);
	}
	printf("%d assets checked\n", assets);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
