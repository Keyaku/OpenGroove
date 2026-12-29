/* vk_fx.c — a shader effect's stages built for the Vulkan back end (vk_fx.h). */
#include "vk_fx.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <dirent.h>

#include "gfx_gl.h"   /* the effects' library and the meshes' vertex shader, the texts OpenGL compiles */
#include "shc.h"

#ifdef BUST_VULKAN

#include "vk/glsl.h"

static char const MARKER[] = "//@FX@";

static bool name_char(char const ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_'; }

/* Whether `text` holds `word` as a whole name. */
static bool has_word(char const *const text, char const *const word)
{
	size_t const len = strlen(word);
	for (char const *at = text ? strstr(text, word) : NULL; at; at = strstr(at + 1, word)) {
		if ((at == text || !name_char(at[-1])) && !name_char(at[len])) {
			return true;
		}
	}
	return false;
}

/* ── The builds kept between runs ── */

enum { CACHE_HEAD = 28, CACHE_VERSION = 1 };
static char const CACHE_MAGIC[4] = { 'B', 'S', 'P', 'V' };
static char g_cache[400];
static atomic_int g_compiled, g_cached;   /* a build may be made on a thread */

void bust_vk_fx_counts(int *const compiled, int *const cached) { *compiled = atomic_load(&g_compiled); *cached = atomic_load(&g_cached); }

void bust_vk_fx_cache_dir(char const *const dir)
{
	g_cache[0] = '\0';
	if (!dir || strlen(dir) + 1 > sizeof g_cache) {
		return;
	}
	snprintf(g_cache, sizeof g_cache, "%s", dir);
	DIR *const d = opendir(dir);
	if (!d) {
		return;
	}
	int files = 0;
	for (struct dirent const *e = readdir(d); e; e = readdir(d)) {
		files += strstr(e->d_name, ".spv") != NULL;
	}
	if (files > BUST_VK_FX_CACHE_MAX) {
		rewinddir(d);
		for (struct dirent const *e = readdir(d); e; e = readdir(d)) {
			char path[sizeof g_cache + 280];
			if (strstr(e->d_name, ".spv") && snprintf(path, sizeof path, "%s/%s", dir, e->d_name) < (int)sizeof path) {
				remove(path);
			}
		}
	}
	closedir(d);
}

/* What a build depends on: the whole text, its defines, its stage and the compiler. Two hashes: one names the file,
 * the other is checked inside it. */
static void cache_key(char const *const src, size_t const n, int const stage, char const *const *const defs, int const ndefs,
	u64 *const name, u32 *const check)
{
	u64 h = 14695981039346656037u;
	u32 c = bust_fnv(0x9e3779b9u, src, n);
	for (size_t i = 0; i < n; i++) {
		h = (h ^ (u8)src[i]) * 1099511628211u;
	}
	u32 const more[2] = { (u32)stage, bust_shc_version() };
	for (int k = 0; k < 2; k++) {
		h = (h ^ more[k]) * 1099511628211u;
		c = bust_fnv(c, &more[k], sizeof more[k]);
	}
	for (int k = 0; k < ndefs; k++) {
		size_t const len = strlen(defs[k]) + 1;
		for (size_t i = 0; i < len; i++) {
			h = (h ^ (u8)defs[k][i]) * 1099511628211u;
		}
		c = bust_fnv(c, defs[k], len);
	}
	*name = h;
	*check = c;
}

static void cache_path(u64 const name, char *const path, size_t const size)
{
	snprintf(path, size, "%s/%08x%08x.spv", g_cache, (unsigned)(name >> 32), (unsigned)name);
}

/* A kept build: the header (magic, format, the text's length and second hash, the words' count and sum), then the
 * words, little-endian. NULL when there is none or the file is not this text's, whole. */
static u32 *cache_load(u64 const name, u32 const check, size_t const text, size_t *const words)
{
	char path[sizeof g_cache + 32];
	cache_path(name, path, sizeof path);
	FILE *const f = g_cache[0] ? fopen(path, "rb") : NULL;
	if (!f) {
		return NULL;
	}
	u8 head[CACHE_HEAD];
	u32 *out = NULL;
	if (fread(head, 1, CACHE_HEAD, f) == CACHE_HEAD && !memcmp(head, CACHE_MAGIC, 4) && rd32(head + 4) == CACHE_VERSION
		&& rd32(head + 8) == (u32)text && rd32(head + 12) == check) {
		u32 const n = rd32(head + 16);
		u8 *const raw = n > 5 && n <= (16u << 20) ? bust_alloc((size_t)n * 4) : NULL;
		out = raw ? bust_alloc((size_t)n * sizeof *out) : NULL;
		if (out && fread(raw, 4, n, f) == n && bust_fnv(0, raw, (size_t)n * 4) == rd32(head + 20)) {
			for (u32 k = 0; k < n; k++) {
				out[k] = rd32(raw + (size_t)k * 4);
			}
			*words = n;
		} else {
			bust_free(out);
			out = NULL;
		}
		bust_free(raw);
	}
	fclose(f);
	return out;
}

/* The build written beside the others, under another name first so that a reader never meets half a file. */
static void cache_store(u64 const name, u32 const check, size_t const text, u32 const *const spv, size_t const words)
{
	if (!g_cache[0]) {
		return;
	}
	char path[sizeof g_cache + 32], part[sizeof g_cache + 40];
	cache_path(name, path, sizeof path);
	snprintf(part, sizeof part, "%s.part", path);
	size_t const size = CACHE_HEAD + words * 4;
	u8 *const raw = bust_alloc(size);
	FILE *const f = raw ? fopen(part, "wb") : NULL;
	if (!f) {
		bust_free(raw);
		return;
	}
	for (size_t k = 0; k < words; k++) {
		wr32(raw + CACHE_HEAD + k * 4, spv[k]);
	}
	memcpy(raw, CACHE_MAGIC, 4);
	wr32(raw + 4, CACHE_VERSION); wr32(raw + 8, (u32)text); wr32(raw + 12, check); wr32(raw + 16, (u32)words);
	wr32(raw + 20, bust_fnv(0, raw + CACHE_HEAD, words * 4)); wr32(raw + 24, 0);
	bool const whole = fwrite(raw, 1, size, f) == size;
	bool const closed = fclose(f) == 0;
	bust_free(raw);
	remove(path);
	if (!whole || !closed || rename(part, path) != 0) {
		remove(part);
	}
}

static void fail(char *const err, size_t const err_size, char const *const what, char const *const why)
{
	if (err && err_size) {
		snprintf(err, err_size, "the %s: %s", what, why);
	}
}

u32 *bust_vk_fx_build(bust_vk_effect const *const fx, bust_vk_fx_stage const stage, int const buffer, size_t *const words,
	char *const err, size_t const err_size)
{
	static char const *const names[] = { "shade stage", "post stage", "screen stage", "buffer's pass", "vertex stage", "vertex stage", "outline's code" };
	char const *const what = names[stage];
	/* the buffers are the post stage's when there is one, else the screen stage's; fx_v, the vertex stage's own four
	 * values, is handed on only when the vertex or the shade stage names it */
	bool const post = fx->post != NULL;
	bool const vary = fx->vertex && (has_word(fx->vertex, "fx_v") || has_word(fx->shade, "fx_v"));
	char const *tmpl = NULL, *in = NULL, *code = NULL, *defs[3] = { NULL };
	int ndefs = 0, shc_stage = BUST_SHC_FRAGMENT;
	bool decls = false;
	*words = 0;
	switch (stage) {
	case BUST_VK_FX_SHADE:
		tmpl = bust_vk_glsl_scene_frag; in = "FX_IN_SHADE"; code = fx->shade;
		defs[ndefs++] = "FX";
		break;
	case BUST_VK_FX_POST:
		tmpl = bust_vk_glsl_fx_post_glsl; in = "FX_IN_POST"; code = fx->post; decls = true;
		defs[ndefs++] = "FX";
		break;
	case BUST_VK_FX_SCREEN:
		tmpl = bust_vk_glsl_fx_screen_glsl; in = "FX_IN_SCREEN"; code = fx->screen; decls = !post;
		defs[ndefs++] = "FX";
		break;
	case BUST_VK_FX_BUFFER:
		tmpl = post ? bust_vk_glsl_fx_post_glsl : bust_vk_glsl_fx_screen_glsl; in = post ? "FX_IN_POST" : "FX_IN_SCREEN";
		code = buffer >= 0 && buffer < fx->buffers ? fx->buf_code[buffer] : NULL; decls = true;
		defs[ndefs++] = "FX"; defs[ndefs++] = "FX_BUFFER";
		break;
	case BUST_VK_FX_VERTEX: case BUST_VK_FX_MESH_VERTEX:
		tmpl = stage == BUST_VK_FX_VERTEX ? bust_vk_glsl_scene_vert : bust_gl_mesh_glsl(); in = "FX_IN_VERTEX"; code = fx->vertex;
		shc_stage = BUST_SHC_VERTEX;
		break;
	default:
		tmpl = bust_gl_mesh_glsl(); in = "FX_IN_VERTEX"; code = fx->outline;
		shc_stage = BUST_SHC_VERTEX;
		defs[ndefs++] = "HULL"; defs[ndefs++] = "FX_OUTLINE";
		break;
	}
	/* with a vertex stage the shade stage takes the light as that stage left it */
	if (fx->vertex && (stage == BUST_VK_FX_SHADE || stage == BUST_VK_FX_VERTEX || stage == BUST_VK_FX_MESH_VERTEX)) {
		defs[ndefs++] = "FX_VERTEX";
		if (vary) {
			defs[ndefs++] = "FX_VARY";
		}
	}
	char const *const marker = strstr(tmpl, MARKER);
	if (!code || !marker || fx->params < 0 || fx->params > BUST_VK_FX_PARAMS || fx->buffers < 0 || fx->buffers > BUST_VK_FX_BUFFERS) {
		fail(err, err_size, what, !code ? "it has no code" : "too many parameters or buffers");
		return NULL;
	}
	char const *const lib = bust_gl_fx_lib();
	size_t const cap = strlen(tmpl) + strlen(lib) + strlen(code) + 256 * (size_t)(fx->params + fx->buffers) + 256;
	char *const src = bust_alloc(cap);
	if (!src) {
		fail(err, err_size, what, "out of memory");
		return NULL;
	}
	/* the shader up to its marker; the parameters, each a specialisation constant (what its value switches off is left
	 * out of the pipeline's code: gfx_vk.c fx_spec); the stage's name for the library, the library, the buffers'
	 * readers (buffer k's sampler on set 1, binding k: gfx_vk.c fxb_set_layout); the code, its lines counted from 1; the
	 * rest of the shader */
	size_t n = (size_t)(marker - tmpl);
	memcpy(src, tmpl, n);
	for (int k = 0; k < fx->params; k++) {
		n += (size_t)snprintf(src + n, cap - n, "layout(constant_id = %d) const float fx_%.64s = 0.0;\n", 8 + k, fx->param_name[k] ? fx->param_name[k] : "");
	}
	n += (size_t)snprintf(src + n, cap - n, "#define %s 1\n%s", in, lib);
	for (int k = 0; decls && k < fx->buffers; k++) {
		n += (size_t)snprintf(src + n, cap - n, "layout(set = 1, binding = %d) uniform sampler2D fx_b%d_;\nvec3 fx_%.64s(vec2 uv) { return texture(fx_b%d_, uv).rgb; }\n",
			k, k, fx->buf_id[k] ? fx->buf_id[k] : "", k);
	}
	n += (size_t)snprintf(src + n, cap - n, "#line 1\n%s\n%s", code, marker + sizeof MARKER - 1);
	u64 name = 0;
	u32 check = 0;
	cache_key(src, n, shc_stage, defs, ndefs, &name, &check);
	u32 *const kept = cache_load(name, check, n, words);
	if (kept) {
		atomic_fetch_add(&g_cached, 1);
		bust_free(src);
		return kept;
	}
	char why[400];
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	u32 *const spv = bust_shc_compile(src, n, shc_stage, defs, ndefs, words, why, sizeof why);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	bust_free(src);
	if (spv) {
		atomic_fetch_add(&g_compiled, 1);
		bust_infof("vulkan: effect: the %s compiled in %.1f ms (%zu words)\n", what,
			(f64)(t1.tv_sec - t0.tv_sec) * 1e3 + (f64)(t1.tv_nsec - t0.tv_nsec) / 1e6, *words);
		cache_store(name, check, n, spv, *words);
	}
	if (!spv) {
		/* an error past the stage's own lines is in the engine's text after it, where its function is called */
		int line = 0, lines = 1;
		for (char const *p = code; *p; p++) {
			lines += *p == '\n';
		}
		char const *const colon = strchr(why, ':');
		if (sscanf(why, "line %d:", &line) == 1 && line > lines && colon) {
			char where[440];
			snprintf(where, sizeof where, "where the engine calls its function:%s", colon + 1);
			fail(err, err_size, what, where);
		} else {
			fail(err, err_size, what, why);
		}
	}
	return spv;
}

void bust_vk_fx_built_free(bust_vk_fx_built *const b)
{
	for (int k = 0; k < BUST_VK_FX_STAGES; k++) {
		bust_free(b->spv[k]);
	}
	for (int k = 0; k < BUST_VK_FX_BUFFERS; k++) {
		bust_free(b->buf_spv[k]);
	}
	memset(b, 0, sizeof *b);
}

bool bust_vk_fx_build_all(bust_vk_effect const *const fx, bool const screen, bust_vk_fx_built *const out, char *const err, size_t const err_size)
{
	static bust_vk_fx_stage const scene[] = { BUST_VK_FX_SHADE, BUST_VK_FX_POST, BUST_VK_FX_VERTEX, BUST_VK_FX_MESH_VERTEX, BUST_VK_FX_OUTLINE };
	static bust_vk_fx_stage const whole[] = { BUST_VK_FX_SCREEN };
	bust_vk_fx_stage const *const stages = screen ? whole : scene;
	int const count = screen ? BUST_ARRAY_LEN(whole) : BUST_ARRAY_LEN(scene);
	memset(out, 0, sizeof *out);
	bool ok = true;
	bust_shc_hold();
	for (int k = 0; ok && k < count; k++) {
		bust_vk_fx_stage const st = stages[k];
		char const *const code = st == BUST_VK_FX_SHADE ? fx->shade : st == BUST_VK_FX_POST ? fx->post : st == BUST_VK_FX_SCREEN ? fx->screen
			: st == BUST_VK_FX_OUTLINE ? fx->outline : fx->vertex;
		if (code) {
			out->spv[st] = bust_vk_fx_build(fx, st, 0, &out->words[st], err, err_size);
			ok = out->spv[st] != NULL;
		}
	}
	/* the buffers are the post stage's or the screen stage's */
	bool const buffers = screen ? fx->screen != NULL : fx->post != NULL;
	for (int k = 0; ok && buffers && k < fx->buffers && k < BUST_VK_FX_BUFFERS; k++) {
		if (fx->buf_code[k]) {
			out->buf_spv[k] = bust_vk_fx_build(fx, BUST_VK_FX_BUFFER, k, &out->buf_words[k], err, err_size);
			ok = out->buf_spv[k] != NULL;
		}
	}
	bust_shc_release(true);
	if (!ok) {
		bust_vk_fx_built_free(out);
	}
	return ok;
}

char const *bust_vk_fx_text(char const *const file, int *const stage)
{
	static struct { char const *file; char const *const *text; int stage; } const all[] = {
		{ "scene.vert", &bust_vk_glsl_scene_vert, BUST_SHC_VERTEX }, { "scene.frag", &bust_vk_glsl_scene_frag, BUST_SHC_FRAGMENT },
		{ "blit.vert", &bust_vk_glsl_blit_vert, BUST_SHC_VERTEX }, { "turn.vert", &bust_vk_glsl_turn_vert, BUST_SHC_VERTEX },
		{ "turn.frag", &bust_vk_glsl_turn_frag, BUST_SHC_FRAGMENT }, { "picture.frag", &bust_vk_glsl_picture_frag, BUST_SHC_FRAGMENT }, { "store.frag", &bust_vk_glsl_store_frag, BUST_SHC_FRAGMENT },
		{ "fx_turn.vert", &bust_vk_glsl_fx_turn_vert, BUST_SHC_VERTEX }, { "hull.frag", &bust_vk_glsl_hull_frag, BUST_SHC_FRAGMENT },
		{ "fx_post.glsl", &bust_vk_glsl_fx_post_glsl, BUST_SHC_FRAGMENT }, { "fx_screen.glsl", &bust_vk_glsl_fx_screen_glsl, BUST_SHC_FRAGMENT },
	};
	if (!strcmp(file, "mesh.vert")) {
		*stage = BUST_SHC_VERTEX;
		return bust_gl_mesh_glsl();
	}
	for (int k = 0; k < BUST_ARRAY_LEN(all); k++) {
		if (!strcmp(file, all[k].file)) {
			*stage = all[k].stage;
			return *all[k].text;
		}
	}
	return NULL;
}

u32 *bust_vk_fx_builtin(char const *const file, bool const hull, size_t *const words)
{
	int stage = BUST_SHC_VERTEX;
	char const *const text = bust_vk_fx_text(file, &stage);
	*words = 0;
	if (!text) {
		return NULL;
	}
	static char const *const defs[1] = { "HULL" };
	char why[400];
	u32 *const spv = bust_shc_compile(text, strlen(text), stage, defs, hull ? 1 : 0, words, why, sizeof why);
	if (!spv) {
		bust_errorf("vulkan: %s does not compile: %s\n", file, why);
	}
	return spv;
}

#endif
