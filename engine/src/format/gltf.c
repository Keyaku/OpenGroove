/* gltf.c — see gltf.h. */
#include "gltf.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── JSON ─────────────────────────────────────────────────────────────────── */

enum { J_NULL, J_FALSE, J_TRUE, J_NUM, J_STR, J_ARR, J_OBJ };

typedef struct {
	u8 type;
	int child, next;          /* the first member / element, the next sibling (-1 none) */
	int count;
	double num;
	char const *str, *key;    /* into the JSON text (strings without their escapes resolved) */
	int len, keylen;
} jval;

typedef struct {
	char const *p, *end;
	jval *v;
	int n, cap;
	bool bad;
} jparser;

static int jnew(jparser *j, u8 const type)
{
	if (j->n == j->cap) {
		if (j->cap > INT_MAX / 2) {
			j->bad = true; return -1;
		}   /* the value index is an int */
		int const cap = j->cap ? j->cap * 2 : 256;
		jval *const nv = realloc(j->v, (size_t)cap * sizeof *nv);
		if (!nv) {
			j->bad = true; return -1;
		}
		j->v = nv;
		j->cap = cap;
	}
	jval *const v = &j->v[j->n];
	memset(v, 0, sizeof *v);
	v->type = type;
	v->child = v->next = -1;
	return j->n++;
}

static void jws(jparser *j)
{
	while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
		j->p++;
	}
}

static bool jstring(jparser *j, char const **const s, int *len)
{
	if (j->p >= j->end || *j->p != '"') {
		return false;
	}
	char const *q = ++j->p;
	while (j->p < j->end && *j->p != '"') {
		if (*j->p == '\\') {
			j->p++;
		}
		j->p++;
	}
	if (j->p >= j->end) {
		return false;
	}
	*s = q;
	*len = (int)(j->p - q);
	j->p++;
	return true;
}

static int jvalue(jparser *j, int depth);

static int jcompound(jparser *j, int const depth, bool const obj)
{
	int id = jnew(j, obj ? J_OBJ : J_ARR), last = -1;
	if (id < 0) {
		return -1;
	}
	j->p++;
	jws(j);
	if (j->p < j->end && *j->p == (obj ? '}' : ']')) {
		j->p++; return id;
	}
	for (;;) {
		char const *key = NULL;
		int keylen = 0;
		if (obj) {
			jws(j);
			if (!jstring(j, &key, &keylen)) {
				j->bad = true; return -1;
			}
			jws(j);
			if (j->p >= j->end || *j->p != ':') {
				j->bad = true; return -1;
			}
			j->p++;
		}
		int c = jvalue(j, depth + 1);
		if (c < 0) {
			return -1;
		}
		j->v[c].key = key;
		j->v[c].keylen = keylen;
		if (last < 0) {
			j->v[id].child = c;
		} else {
			j->v[last].next = c;
		}
		last = c;
		j->v[id].count++;
		jws(j);
		if (j->p < j->end && *j->p == ',') {
			j->p++; continue;
		}
		if (j->p < j->end && *j->p == (obj ? '}' : ']')) {
			j->p++; return id;
		}
		j->bad = true;
		return -1;
	}
}

static int jvalue(jparser *j, int const depth)
{
	jws(j);
	if (j->p >= j->end || depth > 64) {
		j->bad = true; return -1;
	}
	char c = *j->p;
	if (c == '{' || c == '[') {
		return jcompound(j, depth, c == '{');
	}
	if (c == '"') {
		int const id = jnew(j, J_STR);
		if (id < 0 || !jstring(j, &j->v[id].str, &j->v[id].len)) {
			j->bad = true; return -1;
		}
		return id;
	}
	if (!strncmp(j->p, "true", 4)) {
		j->p += 4; return jnew(j, J_TRUE);
	}
	if (!strncmp(j->p, "false", 5)) {
		j->p += 5; return jnew(j, J_FALSE);
	}
	if (!strncmp(j->p, "null", 4)) {
		j->p += 4; return jnew(j, J_NULL);
	}
	char *e;
	double const d = strtod(j->p, &e);
	if (e == j->p || e > j->end) {
		j->bad = true; return -1;
	}
	j->p = e;
	int const id = jnew(j, J_NUM);
	if (id >= 0) {
		j->v[id].num = d;
	}
	return id;
}

static int jget(jparser const *j, int const obj, char const *const key)
{
	if (obj < 0 || j->v[obj].type != J_OBJ) {
		return -1;
	}
	size_t const kl = strlen(key);
	for (int c = j->v[obj].child; c >= 0; c = j->v[c].next) {
		if ((size_t)j->v[c].keylen == kl && !memcmp(j->v[c].key, key, kl)) {
			return c;
		}
	}
	return -1;
}

static int jat(jparser const *j, int arr, int i)
{
	if (arr < 0 || j->v[arr].type != J_ARR) {
		return -1;
	}
	int c = j->v[arr].child;
	while (c >= 0 && i > 0) {
		c = j->v[c].next;
		i--;
	}
	return c;
}

static double jnum(jparser const *j, int const v, double const def) { return v >= 0 && j->v[v].type == J_NUM ? j->v[v].num : def; }
/* A number as an int: `def` when it is absent or not one an int holds (out of range, NaN) */
static int jnum_int(jparser const *j, int const v, int const def)
{
	double const x = jnum(j, v, def);
	return x >= -2147483648.0 && x < 2147483648.0 ? (int)x : def;
}
static int jint(jparser const *j, int const obj, char const *const key, int const def) { return jnum_int(j, jget(j, obj, key), def); }
static int jcount(jparser const *j, int const v) { return v >= 0 && (j->v[v].type == J_ARR || j->v[v].type == J_OBJ) ? j->v[v].count : 0; }

static void jstr(jparser const *j, int const v, char *const out, size_t const size)
{
	out[0] = 0;
	if (v < 0 || j->v[v].type != J_STR || !size) {
		return;
	}
	size_t n = 0;
	for (int i = 0; i < j->v[v].len && n + 1 < size; i++) {
		char c = j->v[v].str[i];
		if (c == '\\' && i + 1 < j->v[v].len) {
			c = j->v[v].str[++i];
			if (c == 'n') {
				c = '\n';
			} else if (c == 't') {
				c = '\t';
			} else if (c == 'u') {
				i += 4; c = '?';
			}
		}
		out[n++] = c;
	}
	out[n] = 0;
}

static bool jstreq(jparser const *j, int const v, char const *const s)
{
	return v >= 0 && j->v[v].type == J_STR && (size_t)j->v[v].len == strlen(s) && !memcmp(j->v[v].str, s, strlen(s));
}

/* ── GLB ──────────────────────────────────────────────────────────────────── */

typedef struct {
	jparser j;
	u8 const *bin;
	size_t bin_size;
	char *err;
	size_t err_size;
} reader;

static bool fail(reader *r, char const *const msg)
{
	if (r->err && r->err_size) {
		snprintf(r->err, r->err_size, "%s", msg);
	}
	return false;
}

/* bufferView v's bytes in the BIN chunk */
static u8 const *view(reader const *r, int const v, size_t *len, int *stride)
{
	int bv = jat(&r->j, jget(&r->j, 0, "bufferViews"), v);
	if (bv < 0 || jint(&r->j, bv, "buffer", 0) != 0) {
		return NULL;
	}
	int const off = jint(&r->j, bv, "byteOffset", 0), n = jint(&r->j, bv, "byteLength", 0), st = jint(&r->j, bv, "byteStride", 0);
	if (!r->bin || off < 0 || n < 0 || st < 0 || (size_t)off > r->bin_size || (size_t)n > r->bin_size - (size_t)off) {
		return NULL;
	}
	if (len) {
		*len = (size_t)n;
	}
	if (stride) {
		*stride = st;
	}
	return r->bin + off;
}

static f32 component(u8 const *const p, int const type, bool const norm)
{
	switch (type) {
	case 5120: { s8 const v = (s8)p[0]; return norm ? fmaxf((f32)v / 127.0f, -1.0f) : (f32)v; }
	case 5121: return norm ? (f32)p[0] / 255.0f : (f32)p[0];
	case 5122: { s16 const v = (s16)rd16(p); return norm ? fmaxf((f32)v / 32767.0f, -1.0f) : (f32)v; }
	case 5123: return norm ? (f32)rd16(p) / 65535.0f : (f32)rd16(p);
	case 5125: return (f32)rd32(p);
	case 5126: { u32 const w = rd32(p); f32 f; memcpy(&f, &w, 4); return f; }
	default: return 0.0f;
	}
}

static int comp_size(int const type) { return type == 5120 || type == 5121 ? 1 : type == 5122 || type == 5123 ? 2 : 4; }

/* accessor a as floats (`want` components each, missing ones from `fill`); its count, or -1 */
static int accessor_f(reader const *r, int const a, int const want, f32 const fill, f32 **const out)
{
	int acc = jat(&r->j, jget(&r->j, 0, "accessors"), a);
	if (acc < 0) {
		return -1;
	}
	if (jget(&r->j, acc, "sparse") >= 0) {
		return -1;
	}
	int const count = jint(&r->j, acc, "count", 0), ct = jint(&r->j, acc, "componentType", 0);
	int const ty = jget(&r->j, acc, "type");
	int const comps = jstreq(&r->j, ty, "SCALAR") ? 1 : jstreq(&r->j, ty, "VEC2") ? 2 : jstreq(&r->j, ty, "VEC3") ? 3 : jstreq(&r->j, ty, "VEC4") ? 4
		: jstreq(&r->j, ty, "MAT4") && ct == 5126 ? 16 : 0;
	bool const norm = jget(&r->j, acc, "normalized") >= 0 && r->j.v[jget(&r->j, acc, "normalized")].type == J_TRUE;
	size_t len = 0;
	int stride = 0;
	u8 const *base = view(r, jint(&r->j, acc, "bufferView", -1), &len, &stride);
	if (!base || !comps || count <= 0) {
		return -1;
	}
	int const esize = comps * comp_size(ct);
	if (!stride) {
		stride = esize;
	}
	int const off_i = jint(&r->j, acc, "byteOffset", 0);
	size_t const off = (size_t)off_i;
	/* the last element's end inside the view, in steps that cannot wrap (the count and the stride are ints) */
	if (off_i < 0 || off > len || (size_t)(count - 1) * (size_t)stride + (size_t)esize > len - off) {
		return -1;
	}
	f32 *const o = bust_calloc((size_t)count * (size_t)want, sizeof *o);
	if (!o) {
		return -1;
	}
	for (int i = 0; i < count; i++) {
		for (int k = 0; k < want; k++) {
			o[i * want + k] = k < comps ? component(base + off + (size_t)i * (size_t)stride + (size_t)(k * comp_size(ct)), ct, norm) : fill;
		}
	}
	*out = o;
	return count;
}

void bust_gltf_trs_matrix(f32 m[16], f32 const t[3], f32 const q[4], f32 const s[3])
{
	f32 const x = q[0], y = q[1], z = q[2], w = q[3];
	f32 r[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
		2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
		2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) };
	for (int c = 0; c < 3; c++) {
		for (int k = 0; k < 3; k++) {
			m[c * 4 + k] = r[c * 3 + k] * s[c];
		}
	}
	m[3] = m[7] = m[11] = 0;
	m[12] = t[0]; m[13] = t[1]; m[14] = t[2]; m[15] = 1;
}

static bool read_nodes(reader *r, bust_gltf *const g)
{
	int const arr = jget(&r->j, 0, "nodes");
	g->node_count = jcount(&r->j, arr);
	if (!g->node_count) {
		return true;
	}
	g->node = bust_calloc((size_t)g->node_count, sizeof *g->node);
	if (!g->node) {
		return fail(r, "out of memory");
	}
	for (int i = 0; i < g->node_count; i++) {
		g->node[i].parent = -1;
	}
	for (int i = 0; i < g->node_count; i++) {
		int n = jat(&r->j, arr, i);
		bust_gltf_node *const d = &g->node[i];
		jstr(&r->j, jget(&r->j, n, "name"), d->name, sizeof d->name);
		d->mesh = jint(&r->j, n, "mesh", -1);
		d->skin = jint(&r->j, n, "skin", -1);
		int const nw = jget(&r->j, n, "weights");
		if (jcount(&r->j, nw)) {
			d->weight_count = jcount(&r->j, nw);
			d->weights = bust_calloc((size_t)d->weight_count, sizeof *d->weights);
			if (!d->weights) {
				return fail(r, "out of memory");
			}
			for (int k = 0; k < d->weight_count; k++) {
				d->weights[k] = (f32)jnum(&r->j, jat(&r->j, nw, k), 0);
			}
		}
		d->t[0] = d->t[1] = d->t[2] = 0; d->r[0] = d->r[1] = d->r[2] = 0; d->r[3] = 1; d->s[0] = d->s[1] = d->s[2] = 1;
		int const mx = jget(&r->j, n, "matrix");
		if (jcount(&r->j, mx) == 16) {
			for (int k = 0; k < 16; k++) {
				d->matrix[k] = (f32)jnum(&r->j, jat(&r->j, mx, k), 0);
			}
			d->t[0] = d->matrix[12]; d->t[1] = d->matrix[13]; d->t[2] = d->matrix[14];
		} else {
			int t = jget(&r->j, n, "translation"), q = jget(&r->j, n, "rotation"), s = jget(&r->j, n, "scale");
			for (int k = 0; k < 3; k++) {
				d->t[k] = (f32)jnum(&r->j, jat(&r->j, t, k), 0); d->s[k] = (f32)jnum(&r->j, jat(&r->j, s, k), 1);
			}
			for (int k = 0; k < 4; k++) {
				d->r[k] = (f32)jnum(&r->j, jat(&r->j, q, k), k == 3 ? 1 : 0);
			}
			bust_gltf_trs_matrix(d->matrix, d->t, d->r, d->s);
		}
		int const ch = jget(&r->j, n, "children");
		for (int k = 0; k < jcount(&r->j, ch); k++) {
			int const c = jnum_int(&r->j, jat(&r->j, ch, k), -1);
			if (c < 0 || c >= g->node_count || c == i || g->node[c].parent >= 0) {
				return fail(r, "a bad node hierarchy");
			}
			g->node[c].parent = i;
		}
	}
	return true;
}

static bool read_meshes(reader *r, bust_gltf *const g)
{
	int const arr = jget(&r->j, 0, "meshes");
	g->mesh_count = jcount(&r->j, arr);
	if (!g->mesh_count) {
		return true;
	}
	g->mesh = bust_calloc((size_t)g->mesh_count, sizeof *g->mesh);
	if (!g->mesh) {
		return fail(r, "out of memory");
	}
	for (int i = 0; i < g->mesh_count; i++) {
		int const m = jat(&r->j, arr, i);
		bust_gltf_mesh *const d = &g->mesh[i];
		jstr(&r->j, jget(&r->j, m, "name"), d->name, sizeof d->name);
		int const mw = jget(&r->j, m, "weights");
		if (jcount(&r->j, mw)) {
			d->weight_count = jcount(&r->j, mw);
			d->weights = bust_calloc((size_t)d->weight_count, sizeof *d->weights);
			if (!d->weights) {
				return fail(r, "out of memory");
			}
			for (int k = 0; k < d->weight_count; k++) {
				d->weights[k] = (f32)jnum(&r->j, jat(&r->j, mw, k), 0);
			}
		}
		int const prims = jget(&r->j, m, "primitives");
		d->primitive_count = jcount(&r->j, prims);
		d->primitive = bust_calloc((size_t)(d->primitive_count ? d->primitive_count : 1), sizeof *d->primitive);
		if (!d->primitive) {
			return fail(r, "out of memory");
		}
		for (int k = 0; k < d->primitive_count; k++) {
			int p = jat(&r->j, prims, k);
			bust_gltf_primitive *const o = &d->primitive[k];
			int const mode = jint(&r->j, p, "mode", 4);
			if (mode != 4 && mode != 0) {
				return fail(r, "only triangle (and point) primitives are read");
			}
			o->material = jint(&r->j, p, "material", -1);
			int at = jget(&r->j, p, "attributes");
			o->vertex_count = accessor_f(r, jint(&r->j, at, "POSITION", -1), 3, 0, &o->pos);
			if (o->vertex_count <= 0) {
				return fail(r, "a primitive without readable positions");
			}
			int const uvn = jget(&r->j, at, "TEXCOORD_0") >= 0 ? accessor_f(r, jint(&r->j, at, "TEXCOORD_0", -1), 2, 0, &o->uv) : 0;
			if (uvn > 0 && uvn != o->vertex_count) {
				return fail(r, "texture coordinates of another count");
			}
			int const cn = jget(&r->j, at, "COLOR_0") >= 0 ? accessor_f(r, jint(&r->j, at, "COLOR_0", -1), 4, 1, &o->colour) : 0;
			if (cn > 0 && cn != o->vertex_count) {
				return fail(r, "vertex colours of another count");
			}
			int const nn = jget(&r->j, at, "NORMAL") >= 0 ? accessor_f(r, jint(&r->j, at, "NORMAL", -1), 3, 0, &o->normal) : 0;
			if (nn > 0 && nn != o->vertex_count) {
				return fail(r, "normals of another count");
			}
			if (jget(&r->j, at, "JOINTS_0") >= 0) {
				f32 *jf = NULL, *wf = NULL;
				int jn = accessor_f(r, jint(&r->j, at, "JOINTS_0", -1), 4, 0, &jf);
				int wn = accessor_f(r, jint(&r->j, at, "WEIGHTS_0", -1), 4, 0, &wf);
				if (jn != o->vertex_count || wn != o->vertex_count) {
					bust_free(jf); bust_free(wf); return fail(r, "joints or weights of another count");
				}
				o->joints = bust_calloc((size_t)jn * 4, sizeof *o->joints);
				if (!o->joints) {
					bust_free(jf); bust_free(wf); return fail(r, "out of memory");
				}
				for (int q = 0; q < jn * 4; q++) {
					o->joints[q] = (u16)(jf[q] > 0 ? (jf[q] > 65535 ? 65535 : jf[q]) : 0);   /* NaN 0 */
				}
				o->weights = wf;
				bust_free(jf);
			}
			int const tg = jget(&r->j, p, "targets");
			if (jcount(&r->j, tg)) {
				o->target_count = jcount(&r->j, tg);
				o->target_pos = bust_calloc((size_t)o->target_count, sizeof *o->target_pos);
				if (!o->target_pos) {
					return fail(r, "out of memory");
				}
				for (int q = 0; q < o->target_count; q++) {
					int const t = jat(&r->j, tg, q);
					if (jget(&r->j, t, "POSITION") < 0) {
						continue;
					}
					if (accessor_f(r, jint(&r->j, t, "POSITION", -1), 3, 0, &o->target_pos[q]) != o->vertex_count) {
						return fail(r, "a morph target of another count");
					}
				}
			}
			int ia = jint(&r->j, p, "indices", -1);
			if (mode == 0) {
				continue;   /* points: the vertices only (a data node's) */
			}
			if (ia >= 0) {
				f32 *idx = NULL;
				int n = accessor_f(r, ia, 1, 0, &idx);
				if (n <= 0 || n % 3) {
					bust_free(idx); return fail(r, "bad indices");
				}
				o->index = bust_calloc((size_t)n, sizeof *o->index);
				if (!o->index) {
					bust_free(idx); return fail(r, "out of memory");
				}
				for (int q = 0; q < n; q++) {
					if (!(idx[q] >= 0.0f && idx[q] < (f32)o->vertex_count)) {   /* NaN fails too, before the conversion */
						bust_free(idx); return fail(r, "an index past the vertices");
					}
					o->index[q] = (u32)idx[q];
				}
				o->index_count = n;
				bust_free(idx);
			} else {
				if (o->vertex_count % 3) {
					return fail(r, "an unindexed primitive not in triangles");
				}
				o->index = bust_calloc((size_t)o->vertex_count, sizeof *o->index);
				if (!o->index) {
					return fail(r, "out of memory");
				}
				for (int q = 0; q < o->vertex_count; q++) {
					o->index[q] = (u32)q;
				}
				o->index_count = o->vertex_count;
			}
		}
	}
	return true;
}

static int b64(char const c)
{
	return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
}

static bool read_images(reader *r, bust_gltf *const g)
{
	int const arr = jget(&r->j, 0, "images");
	g->image_count = jcount(&r->j, arr);
	if (!g->image_count) {
		return true;
	}
	g->image = bust_calloc((size_t)g->image_count, sizeof *g->image);
	if (!g->image) {
		return fail(r, "out of memory");
	}
	for (int i = 0; i < g->image_count; i++) {
		int const im = jat(&r->j, arr, i);
		bust_gltf_image *const d = &g->image[i];
		jstr(&r->j, jget(&r->j, im, "mimeType"), d->mime, sizeof d->mime);
		int bv = jint(&r->j, im, "bufferView", -1);
		if (bv >= 0) {
			size_t len = 0;
			u8 const *p = view(r, bv, &len, NULL);
			if (!p) {
				return fail(r, "an image's bufferView");
			}
			d->data = bust_calloc(len ? len : 1, 1);
			if (!d->data) {
				return fail(r, "out of memory");
			}
			memcpy(d->data, p, len);
			d->size = len;
			continue;
		}
		int const u = jget(&r->j, im, "uri");
		if (u < 0) {
			return fail(r, "an image without data");
		}
		if (r->j.v[u].len > 5 && !memcmp(r->j.v[u].str, "data:", 5)) {   /* data:<mime>;base64,<...> */
			char const *const s = r->j.v[u].str, *const e = s + r->j.v[u].len, *const c = memchr(s, ',', (size_t)(e - s));
			if (!c) {
				return fail(r, "a bad data uri");
			}
			d->data = bust_calloc((size_t)(e - c) * 3 / 4 + 4, 1);
			if (!d->data) {
				return fail(r, "out of memory");
			}
			u32 acc = 0;
			int bits = 0;
			for (char const *q = c + 1; q < e; q++) {
				int const v = b64(*q);
				if (v < 0) {
					continue;
				}
				acc = (acc << 6) | (u32)v;
				bits += 6;
				if (bits >= 8) {
					bits -= 8; d->data[d->size++] = (u8)(acc >> bits);
				}
			}
		} else {
			jstr(&r->j, u, d->uri, sizeof d->uri);
		}
	}
	return true;
}

static bool read_materials(reader *const r, bust_gltf *const g)
{
	int const arr = jget(&r->j, 0, "materials"), tex = jget(&r->j, 0, "textures");
	g->material_count = jcount(&r->j, arr);
	if (!g->material_count) {
		return true;
	}
	g->material = bust_calloc((size_t)g->material_count, sizeof *g->material);
	if (!g->material) {
		return fail(r, "out of memory");
	}
	for (int i = 0; i < g->material_count; i++) {
		int const m = jat(&r->j, arr, i);
		bust_gltf_material *const d = &g->material[i];
		jstr(&r->j, jget(&r->j, m, "name"), d->name, sizeof d->name);
		int const pbr = jget(&r->j, m, "pbrMetallicRoughness"), f = jget(&r->j, pbr, "baseColorFactor");
		for (int k = 0; k < 4; k++) {
			d->colour[k] = (f32)jnum(&r->j, jat(&r->j, f, k), 1);
		}
		d->image = -1;
		int const bt = jget(&r->j, pbr, "baseColorTexture");
		if (bt >= 0) {
			int const t = jat(&r->j, tex, jint(&r->j, bt, "index", -1));
			d->image = jint(&r->j, t, "source", -1);
			if (d->image >= g->image_count) {
				d->image = -1;
			}
		}
		int const am = jget(&r->j, m, "alphaMode");
		d->alpha = jstreq(&r->j, am, "MASK") ? 1 : jstreq(&r->j, am, "BLEND") ? 2 : 0;
		int const ds = jget(&r->j, m, "doubleSided");
		d->double_sided = ds >= 0 && r->j.v[ds].type == J_TRUE;
	}
	return true;
}

static bool read_skins(reader *const r, bust_gltf *const g)
{
	int const arr = jget(&r->j, 0, "skins");
	g->skin_count = jcount(&r->j, arr);
	if (!g->skin_count) {
		return true;
	}
	g->skin = bust_calloc((size_t)g->skin_count, sizeof *g->skin);
	if (!g->skin) {
		return fail(r, "out of memory");
	}
	for (int i = 0; i < g->skin_count; i++) {
		int const sk = jat(&r->j, arr, i), js = jget(&r->j, sk, "joints");
		bust_gltf_skin *const d = &g->skin[i];
		jstr(&r->j, jget(&r->j, sk, "name"), d->name, sizeof d->name);
		d->skeleton = jint(&r->j, sk, "skeleton", -1);
		d->joint_count = jcount(&r->j, js);
		if (!d->joint_count) {
			return fail(r, "a skin without joints");
		}
		d->joint = bust_calloc((size_t)d->joint_count, sizeof *d->joint);
		if (!d->joint) {
			return fail(r, "out of memory");
		}
		for (int k = 0; k < d->joint_count; k++) {
			d->joint[k] = jnum_int(&r->j, jat(&r->j, js, k), -1);
			if (d->joint[k] < 0 || d->joint[k] >= g->node_count) {
				return fail(r, "a skin joint that is not a node");
			}
		}
		if (jget(&r->j, sk, "inverseBindMatrices") >= 0) {
			if (accessor_f(r, jint(&r->j, sk, "inverseBindMatrices", -1), 16, 0, &d->ibm) != d->joint_count) {
				return fail(r, "inverse bind matrices of another count");
			}
		} else {
			d->ibm = bust_calloc((size_t)d->joint_count * 16, sizeof *d->ibm);
			if (!d->ibm) {
				return fail(r, "out of memory");
			}
			for (int k = 0; k < d->joint_count; k++) {
				d->ibm[k * 16] = d->ibm[k * 16 + 5] = d->ibm[k * 16 + 10] = d->ibm[k * 16 + 15] = 1;
			}
		}
	}
	return true;
}

static int jflag(jparser const *const j, int const obj, char const *const key)
{
	int const v = jget(j, obj, key);
	if (v < 0) {
		return -1;
	}
	return j->v[v].type == J_TRUE ? 1 : j->v[v].type == J_FALSE ? 0 : jnum_int(j, v, -1);
}

static bool read_animations(reader *const r, bust_gltf *const g)
{
	int const arr = jget(&r->j, 0, "animations");
	g->animation_count = jcount(&r->j, arr);
	if (!g->animation_count) {
		return true;
	}
	g->animation = bust_calloc((size_t)g->animation_count, sizeof *g->animation);
	if (!g->animation) {
		return fail(r, "out of memory");
	}
	for (int i = 0; i < g->animation_count; i++) {
		int const an = jat(&r->j, arr, i), chs = jget(&r->j, an, "channels"), sms = jget(&r->j, an, "samplers");
		bust_gltf_animation *d = &g->animation[i];
		jstr(&r->j, jget(&r->j, an, "name"), d->name, sizeof d->name);
		int const ex = jget(&r->j, an, "extras");
		d->frames = jflag(&r->j, ex, "frames");
		d->rate = jflag(&r->j, ex, "rate");
		d->phase = jflag(&r->j, ex, "phase");
		d->no_wrap = jflag(&r->j, ex, "no_wrap");
		d->hold = jflag(&r->j, ex, "hold");
		int const sy = jget(&r->j, ex, "sync"), evs = jget(&r->j, ex, "events");
		for (int k = 0; k < jcount(&r->j, sy) && d->sync_count < BUST_GLTF_MAX_SYNC; k++) {
			d->sync[d->sync_count++] = (u16)jnum(&r->j, jat(&r->j, sy, k), 0);
		}
		for (int k = 0; k < jcount(&r->j, evs) && d->event_count < BUST_GLTF_MAX_EVENTS; k++) {
			int const e = jat(&r->j, evs, k);
			if (jcount(&r->j, e) != 3) {
				return fail(r, "an animation event that is not [type, frame, arg]");
			}
			for (int q = 0; q < 3; q++) {
				d->event[d->event_count][q] = (u16)jnum(&r->j, jat(&r->j, e, q), 0);
			}
			d->event_count++;
		}
		d->channel = bust_calloc((size_t)(jcount(&r->j, chs) ? jcount(&r->j, chs) : 1), sizeof *d->channel);
		if (!d->channel) {
			return fail(r, "out of memory");
		}
		for (int k = 0; k < jcount(&r->j, chs); k++) {
			int const ch = jat(&r->j, chs, k), tg = jget(&r->j, ch, "target"), pa = jget(&r->j, tg, "path");
			int const path = jstreq(&r->j, pa, "translation") ? BUST_GLTF_TRANSLATION : jstreq(&r->j, pa, "rotation") ? BUST_GLTF_ROTATION
				: jstreq(&r->j, pa, "scale") ? BUST_GLTF_SCALE : jstreq(&r->j, pa, "weights") ? BUST_GLTF_WEIGHTS : -1;
			int const node = jint(&r->j, tg, "node", -1);
			if (path < 0 || node < 0) {
				continue;   /* a channel aimed by an extension */
			}
			if (node >= g->node_count) {
				return fail(r, "an animation channel on no node");
			}
			int const sm = jat(&r->j, sms, jint(&r->j, ch, "sampler", -1));
			if (sm < 0) {
				return fail(r, "an animation channel without its sampler");
			}
			int const ip = jget(&r->j, sm, "interpolation");
			bust_gltf_channel *const o = &d->channel[d->channel_count];
			o->node = node;
			o->path = path;
			o->interp = jstreq(&r->j, ip, "STEP") ? BUST_GLTF_STEP : jstreq(&r->j, ip, "CUBICSPLINE") ? BUST_GLTF_CUBIC : BUST_GLTF_LINEAR;
			o->comps = path == BUST_GLTF_ROTATION ? 4 : 3;
			o->key_count = accessor_f(r, jint(&r->j, sm, "input", -1), 1, 0, &o->time);
			if (o->key_count <= 0) {
				return fail(r, "an animation sampler without times");
			}
			d->channel_count++;   /* counted now, so the free sees its arrays */
			int const per = o->interp == BUST_GLTF_CUBIC ? 3 : 1;
			if (path == BUST_GLTF_WEIGHTS) {   /* scalars, the node's target count a key */
				int const vn = accessor_f(r, jint(&r->j, sm, "output", -1), 1, 0, &o->value);
				if (vn <= 0 || vn % (o->key_count * per)) {
					return fail(r, "morph weights of another count");
				}
				o->comps = vn / (o->key_count * per);
			} else {
				int const vn = accessor_f(r, jint(&r->j, sm, "output", -1), o->comps, 0, &o->value);
				if (vn != o->key_count * per) {
					return fail(r, "an animation sampler's values of another count");
				}
			}
			for (int q = 1; q < o->key_count; q++) {
				if (o->time[q] < o->time[q - 1]) {
					return fail(r, "an animation's times out of order");
				}
			}
			if (o->time[o->key_count - 1] > d->duration) {
				d->duration = o->time[o->key_count - 1];
			}
		}
	}
	return true;
}

static void nlerp_q(f32 const *const a, f32 const *const b, f32 const u, f32 *const out)
{
	f32 d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], sb = 1.0f;
	if (d < 0) {
		d = -d; sb = -1.0f;
	}
	f32 wa = 1.0f - u, wb = u;
	if (d < 0.9995f) {   /* slerp */
		f32 const th = acosf(d), s = sinf(th);
		wa = sinf((1.0f - u) * th) / s;
		wb = sinf(u * th) / s;
	}
	for (int k = 0; k < 4; k++) {
		out[k] = wa * a[k] + wb * sb * b[k];
	}
}

/* The channel's value at `t`, not yet normalized. */
static void sample_keys(bust_gltf_channel const *const c, f32 const t, f32 *const out)
{
	int const n = c->key_count, w = c->comps, stride = c->interp == BUST_GLTF_CUBIC ? 3 : 1, mid = c->interp == BUST_GLTF_CUBIC ? 1 : 0;
	f32 const *const v = c->value;
	if (t <= c->time[0] || n == 1) {
		memcpy(out, v + (size_t)(mid * w), (size_t)w * sizeof *out);
		return;
	}
	if (t >= c->time[n - 1]) {
		memcpy(out, v + (size_t)(((n - 1) * stride + mid) * w), (size_t)w * sizeof *out);
		return;
	}
	int lo = 0, hi = n - 1;
	while (hi - lo > 1) {
		int const m = (lo + hi) / 2;
		if (c->time[m] <= t) {
			lo = m;
		} else {
			hi = m;
		}
	}
	f32 const dt = c->time[hi] - c->time[lo], u = dt > 0 ? (t - c->time[lo]) / dt : 0.0f;
	f32 const *const a = v + (size_t)((lo * stride + mid) * w), *const b = v + (size_t)((hi * stride + mid) * w);
	if (c->interp == BUST_GLTF_STEP) {
		memcpy(out, a, (size_t)w * sizeof *out);
	} else if (c->interp == BUST_GLTF_CUBIC) {
		f32 const *const ao = v + (size_t)((lo * 3 + 2) * w), *const bi = v + (size_t)((hi * 3) * w);
		f32 const u2 = u * u, u3 = u2 * u;
		f32 const h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
		for (int k = 0; k < w; k++) {
			out[k] = h00 * a[k] + h10 * dt * ao[k] + h01 * b[k] + h11 * dt * bi[k];
		}
	} else if (c->path == BUST_GLTF_ROTATION) {
		nlerp_q(a, b, u, out);
	} else {
		for (int k = 0; k < w; k++) {
			out[k] = a[k] + (b[k] - a[k]) * u;
		}
	}
}

void bust_gltf_sample(bust_gltf_channel const *const c, f32 const t, f32 *const out)
{
	sample_keys(c, t, out);
	if (c->path == BUST_GLTF_ROTATION) {
		f32 const l = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
		if (l > 0) {
			for (int k = 0; k < 4; k++) {
				out[k] /= l;
			}
		} else {
			out[0] = out[1] = out[2] = 0; out[3] = 1;
		}
	}
}

bool bust_gltf_read(bust_gltf *g, u8 const *const data, size_t const size, char *const err, size_t const err_size)
{
	memset(g, 0, sizeof *g);
	reader r;
	memset(&r, 0, sizeof r);
	r.err = err;
	r.err_size = err_size;
	if (size < 20 || rd32(data) != 0x46546c67u || rd32(data + 4) != 2) {
		return fail(&r, "not a glTF 2.0 binary");
	}
	size_t total = rd32(data + 8) < size ? rd32(data + 8) : size, off = 12;
	u8 const *json = NULL;
	size_t json_size = 0;
	while (off + 8 <= total) {
		u32 const len = rd32(data + off), type = rd32(data + off + 4);
		if (len > total - off - 8) {
			return fail(&r, "a truncated chunk");   /* off + 8 + len wraps with a 32-bit size_t */
		}
		if (type == 0x4e4f534au && !json) {
			json = data + off + 8; json_size = len;
		} else if (type == 0x004e4942u && !r.bin) {
			r.bin = data + off + 8; r.bin_size = len;
		}
		off += 8 + ((len + 3u) & ~3u);
	}
	if (!json) {
		return fail(&r, "no JSON chunk");
	}
	r.j.p = (char const *)json;
	r.j.end = (char const *)json + json_size;
	int const root = jvalue(&r.j, 0);
	bool ok = !r.j.bad && root == 0 && r.j.v[0].type == J_OBJ;
	if (!ok) {
		fail(&r, "malformed JSON");
	}
	int const bufs = ok ? jget(&r.j, 0, "buffers") : -1;
	if (ok && jcount(&r.j, bufs) > 1) {
		ok = fail(&r, "more than one buffer");
	}
	if (ok && jget(&r.j, jat(&r.j, bufs, 0), "uri") >= 0) {
		ok = fail(&r, "an external buffer");
	}
	ok = ok && read_nodes(&r, g) && read_meshes(&r, g) && read_images(&r, g) && read_materials(&r, g) && read_skins(&r, g)
		&& read_animations(&r, g);
	if (ok) {
		int const scenes = jget(&r.j, 0, "scenes"), sc = jat(&r.j, scenes, jint(&r.j, 0, "scene", 0)), nodes = jget(&r.j, sc, "nodes");
		g->scene_root_count = jcount(&r.j, nodes);
		if (g->scene_root_count) {
			g->scene_root = bust_calloc((size_t)g->scene_root_count, sizeof *g->scene_root);
			for (int k = 0; g->scene_root && k < g->scene_root_count; k++) {
				g->scene_root[k] = jnum_int(&r.j, jat(&r.j, nodes, k), -1);
			}
		} else {
			for (int i = 0; i < g->node_count; i++) {
				if (g->node[i].parent < 0) {
					g->scene_root_count++;
				}
			}
			g->scene_root = bust_calloc((size_t)(g->scene_root_count ? g->scene_root_count : 1), sizeof *g->scene_root);
			for (int i = 0, k = 0; g->scene_root && i < g->node_count; i++) {
				if (g->node[i].parent < 0) {
					g->scene_root[k++] = i;
				}
			}
		}
	}
	free(r.j.v);
	if (!ok) {
		bust_gltf_free(g);
	}
	return ok;
}

void bust_gltf_free(bust_gltf *const g)
{
	for (int i = 0; i < g->mesh_count; i++) {
		for (int k = 0; k < g->mesh[i].primitive_count; k++) {
			bust_free(g->mesh[i].primitive[k].pos);
			bust_free(g->mesh[i].primitive[k].uv);
			bust_free(g->mesh[i].primitive[k].colour);
			bust_free(g->mesh[i].primitive[k].index);
			bust_free(g->mesh[i].primitive[k].normal);
			bust_free(g->mesh[i].primitive[k].joints);
			bust_free(g->mesh[i].primitive[k].weights);
			for (int q = 0; q < g->mesh[i].primitive[k].target_count; q++) {
				bust_free(g->mesh[i].primitive[k].target_pos[q]);
			}
			bust_free(g->mesh[i].primitive[k].target_pos);
		}
		bust_free(g->mesh[i].primitive);
		bust_free(g->mesh[i].weights);
	}
	for (int i = 0; i < g->node_count; i++) {
		bust_free(g->node[i].weights);
	}
	for (int i = 0; i < g->image_count; i++) {
		bust_free(g->image[i].data);
	}
	for (int i = 0; i < g->skin_count; i++) {
		bust_free(g->skin[i].joint); bust_free(g->skin[i].ibm);
	}
	for (int i = 0; i < g->animation_count; i++) {
		for (int k = 0; k < g->animation[i].channel_count; k++) {
			bust_free(g->animation[i].channel[k].time); bust_free(g->animation[i].channel[k].value);
		}
		bust_free(g->animation[i].channel);
	}
	bust_free(g->skin);
	bust_free(g->animation);
	bust_free(g->node);
	bust_free(g->mesh);
	bust_free(g->material);
	bust_free(g->image);
	bust_free(g->scene_root);
	memset(g, 0, sizeof *g);
}
