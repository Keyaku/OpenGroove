/* shaders.c — see shaders.h. */
#include "shaders.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include "lua.h"

#include "../script/content.h"
#include "../script/mod_files.h"
#include "../script/script.h"
#ifdef BUST_VULKAN
#include "../gfx/gfx_vk.h"
#endif
#include "paths.h"

static bust_shader_def g_def[BUST_SHADERS_MAX];
static int g_count;
static int g_current[BUST_SHADER_KINDS] = { -1, -1 };   /* each kind's chosen effect */
static int g_param[BUST_SHADER_KINDS][BUST_GL_FX_PARAMS];
static unsigned g_gen = 1;            /* bumped by every change of the choice */
static unsigned g_applied_gen;
static void const *g_applied_gl;   /* the back end the effects were applied to: a bust_gl or a bust_vk */
static bool g_vulkan;              /* the last sync's back end was Vulkan */
static int g_compiled[BUST_SHADER_KINDS] = { -2, -2 };   /* the effect each kind's programs were made for */
static bool g_available;
static bool g_es2;                 /* the last sync's back end was OpenGL ES 2.0 */

static void def_free(bust_shader_def *const d)
{
	bust_free(d->shade);
	bust_free(d->post);
	bust_free(d->screen);
	for (int k = 0; k < 3; k++) {
		bust_free(d->spv[k]);
	}
	memset(d, 0, sizeof *d);
}

/* A file beside the definition, whole (shade_file / post_file). */
static char *read_file(char const *const dir, char const *const name)
{
	char path[1200];
	snprintf(path, sizeof path, "%s/%s", dir, name);
	blob b;
	if (!blob_read_file(&b, path)) {
		return NULL;
	}
	if (b.size >= 1 << 20) {
		blob_free(&b); return NULL;
	}
	return (char *)b.data;   /* NUL-terminated by blob_read_file */
}

static void field_text(lua_State *const L, int const t, char const *k, char *const out, size_t n)
{
	lua_getfield(L, t, k);
	char const *s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
	if (s) {
		snprintf(out, n, "%s", s);
	}
	lua_pop(L, 1);
}

/* The GLSL of a stage: `<stage>` inline, else `<stage>_file` beside the definition. */
static char *field_glsl(lua_State *const L, int const t, char const *const stage, char const *const dir)
{
	lua_getfield(L, t, stage);
	char *s = NULL;
	if (lua_type(L, -1) == LUA_TSTRING) {
		char const *v = lua_tostring(L, -1);
		s = bust_alloc(strlen(v) + 1);
		if (s) {
			strcpy(s, v);
		}
	}
	lua_pop(L, 1);
	if (s) {
		return s;
	}
	char key[32], file[256] = "";
	snprintf(key, sizeof key, "%s_file", stage);
	field_text(L, t, key, file, sizeof file);
	return file[0] && !strstr(file, "..") ? read_file(dir, file) : NULL;
}

static bool ident(char const *s)
{
	if (!*s) {
		return false;
	}
	for (; *s; s++) {
		if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_')) {
			return false;
		}
	}
	return true;
}

/* One definition from `<dir>/<stem>.lua`: a table { name, description, params = { { id, label, values, labels, default } },
 * shade / shade_file, post / post_file }. */
static u32 text_hash(char const *const t)
{
	u32 h = 0x811c9dc5u;   /* FNV-1a, as tools/vk_effect.py's; carriage returns left out (a checkout's line endings) */
	for (u8 const *p = (u8 const *)t; *p; p++) {
		if (*p != '\r') {
			h = (h ^ *p) * 0x01000193u;
		}
	}
	return h;
}

/* The definition's Vulkan build, <stem>.spv (tools/vk_effect.py: 'BGFX', the format's version, the parameters' count, the
 * stages' count; 32 bytes a parameter id; per stage its kind, its GLSL's hash, its word count and the words). The version
 * counts the changes of what the scene's vertex shaders hand a shade stage (src/gfx/vk/scene.frag's inputs): a build
 * made for other inputs is not taken. Taken only when it is this definition's: the same parameter ids in order and each
 * stage's GLSL hash. */
enum { SPV_VERSION = 2 };
static void load_spv(char const *const dir, char const *const stem, bust_shader_def *d)
{
	char path[1400];
	snprintf(path, sizeof path, "%.1200s/%.100s.spv", dir, stem);
	blob file;
	if (!blob_read_file(&file, path)) {
		return;
	}
	long const n = (long)file.size;
	u8 *const b = file.data;
	bool const got = n >= 16 && n < 1 << 22;
	char const *const text[3] = { d->shade, d->post, d->screen };
	bool ok = got && rd32(b) == 0x58464742u && rd32(b + 4) == SPV_VERSION && (int)rd32(b + 8) == d->params && rd32(b + 12) <= 3;
	size_t at = 16;
	for (int k = 0; ok && k < d->params; k++, at += 32) {
		ok = at + 32 <= (size_t)n && !strncmp((char const *)b + at, d->param[k].id, 32);
	}
	for (u32 st = 0; st < rd32(b + 12); st++) {
		if (!ok) {
			break;
		}
		if (at + 12 > (size_t)n) {
			ok = false; break;
		}
		u32 const kind = rd32(b + at), hash = rd32(b + at + 4), words = rd32(b + at + 8);
		at += 12;
		if (kind > 2 || !text[kind] || hash != text_hash(text[kind]) || words > ((size_t)n - at) / 4 || d->spv[kind]) {
			ok = false; break;
		}
		d->spv[kind] = bust_alloc((size_t)words * sizeof(u32));
		if (!d->spv[kind]) {
			ok = false; break;
		}
		for (u32 w = 0; w < words; w++) {
			d->spv[kind][w] = rd32(b + at + 4 * (size_t)w);
		}
		d->spv_words[kind] = words;
		at += 4 * (size_t)words;
	}
	for (int k = 0; k < 3; k++) {
		if (!ok) {
			break;
		}
		if (text[k] && !d->spv[k]) {
			ok = false;   /* every stage, or none */
		}
	}
	if (!ok) {
		for (int k = 0; k < 3; k++) {
			bust_free(d->spv[k]); d->spv[k] = NULL; d->spv_words[k] = 0;
		}
		bust_errorf("shaders: %s is not %s.lua's build: run tools/vk_effect.py on it (the effect is OpenGL's alone until then)\n", path, stem);
	}
	bust_free(b);
}

static bool load_def(char const *const dir, char const *const stem, bust_shader_def *const d)
{
	memset(d, 0, sizeof *d);
	char const *const roots[1] = { dir };
	bust_script *const s = bust_script_create(roots, 1);
	if (!s) {
		return false;
	}
	bool ok = bust_script_require(s, stem);
	lua_State *const L = bust_script_state(s);
	if (!ok) {
		bust_errorf("shaders: %s/%s.lua: %s\n", dir, stem, bust_script_error(s));
	} else if (!lua_istable(L, -1)) {
		bust_errorf("shaders: %s/%s.lua: does not return a table\n", dir, stem); ok = false;
	}
	if (ok) {
		int const t = lua_gettop(L);
		snprintf(d->id, sizeof d->id, "%.23s", stem);
		snprintf(d->name, sizeof d->name, "%.39s", stem);
		field_text(L, t, "name", d->name, sizeof d->name);
		field_text(L, t, "description", d->description, sizeof d->description);
		lua_getfield(L, t, "params");
		if (lua_istable(L, -1)) {
			int const pt = lua_gettop(L);
			for (int k = 1; d->params < BUST_GL_FX_PARAMS; k++) {
				lua_rawgeti(L, pt, k);
				if (!lua_istable(L, -1)) {
					lua_pop(L, 1); break;
				}
				int const e = lua_gettop(L);
				bust_shader_param *const p = &d->param[d->params];
				field_text(L, e, "id", p->id, sizeof p->id);
				memcpy(p->label, p->id, sizeof p->id);   /* the id until a label is given */
				field_text(L, e, "label", p->label, sizeof p->label);
				lua_getfield(L, e, "values");
				for (int v = 1; lua_istable(L, -1) && p->count < BUST_SHADER_CHOICES; v++) {
					lua_rawgeti(L, -1, v);
					if (!lua_isnumber(L, -1)) {
						lua_pop(L, 1); break;
					}
					p->value[p->count] = (f32)lua_tonumber(L, -1);
					snprintf(p->text[p->count], sizeof p->text[0], "%g", (double)p->value[p->count]);
					p->count++;
					lua_pop(L, 1);
				}
				lua_pop(L, 1);
				lua_getfield(L, e, "labels");
				for (int v = 1; lua_istable(L, -1) && v <= p->count; v++) {
					lua_rawgeti(L, -1, v);
					if (lua_type(L, -1) == LUA_TSTRING) {
						snprintf(p->text[v - 1], sizeof p->text[0], "%s", lua_tostring(L, -1));
					}
					lua_pop(L, 1);
				}
				lua_pop(L, 1);
				lua_getfield(L, e, "default");
				if (lua_isnumber(L, -1)) {   /* the value nearest the default */
					f32 const want = (f32)lua_tonumber(L, -1);
					for (int v = 1; v < p->count; v++) {
						if (fabsf(p->value[v] - want) < fabsf(p->value[p->def] - want)) {
							p->def = v;
						}
					}
				}
				lua_pop(L, 2);
				if (!ident(p->id) || p->count == 0) {
					bust_errorf("shaders: %s/%s.lua: parameter %d needs an id (letters, digits, _) and values\n", dir, stem, k);
					continue;
				}
				d->params++;
			}
		}
		lua_pop(L, 1);
		d->shade = field_glsl(L, t, "shade", dir);
		d->post = field_glsl(L, t, "post", dir);
		d->screen = field_glsl(L, t, "screen", dir);
		if (!d->shade && !d->post && !d->screen) {
			bust_errorf("shaders: %s/%s.lua: no stage (shade, post or screen)\n", dir, stem); ok = false;
		} else if (d->screen && (d->shade || d->post)) {
			bust_errorf("shaders: %s/%s.lua: a screen shader has the screen stage alone (shade and post are a scene shader's)\n", dir, stem);
			ok = false;
		}
	}
	bust_script_destroy(s);
	if (!ok) {
		def_free(d);
	} else {
		load_spv(dir, stem, d);
	}
	return ok;
}

static int name_cmp(void const *const a, void const *const b) { return strcmp((char const *)a, (char const *)b); }

static void scan_dir(char const *const dir)
{
	DIR *const dd = opendir(dir);
	if (!dd) {
		return;
	}
	struct dirent *e;
	char names[BUST_SHADERS_MAX * 2][64];
	int n = 0;
	while ((e = readdir(dd)) != NULL && n < BUST_SHADERS_MAX * 2) {
		size_t const len = strlen(e->d_name);
		if (len < 5 || len >= sizeof names[0] || strcmp(e->d_name + len - 4, ".lua")) {
			continue;
		}
		snprintf(names[n], sizeof names[n], "%.*s", (int)(len - 4), e->d_name);
		n++;
	}
	closedir(dd);
	/* in name order: the page lists them so on every system */
	qsort(names, (size_t)n, sizeof names[0], name_cmp);
	for (int i = 0; i < n; i++) {
		bust_shader_def d;
		if (!load_def(dir, names[i], &d)) {
			continue;
		}
		int const at = bust_shaders_find(d.id);
		if (at >= 0) {
			def_free(&g_def[at]); g_def[at] = d; continue;
		}
		if (g_count >= BUST_SHADERS_MAX) {
			def_free(&d); continue;
		}
		g_def[g_count++] = d;
	}
}

static void choice_path(char *const out, size_t n) { snprintf(out, n, "%s", bust_config_path("shaders.txt")); }

static void save_choice(void)
{
	char path[1200];
	choice_path(path, sizeof path);
	if (!bust_make_dirs(bust_config_dir())) {
		return;
	}
	FILE *const f = fopen(path, "w");
	if (!f) {
		return;
	}
	fprintf(f, "# shader effects (EXTRA > SHADERS): the scene shader, the screen shader\n");
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		if (g_current[kind] < 0) {
			continue;
		}
		bust_shader_def const *const d = &g_def[g_current[kind]];
		fprintf(f, "%s %s\n", kind == BUST_SHADER_SCREEN ? "screen" : "effect", d->id);
		for (int k = 0; k < d->params; k++) {
			fprintf(f, "param %s %s %g\n", d->id, d->param[k].id, (double)d->param[k].value[g_param[kind][k]]);
		}
	}
	fclose(f);
}

static void reset_params(int kind)
{
	for (int k = 0; k < BUST_GL_FX_PARAMS; k++) {
		g_param[kind][k] = g_current[kind] >= 0 && k < g_def[g_current[kind]].params ? g_def[g_current[kind]].param[k].def : 0;
	}
}

static void load_choice(void)
{
	g_current[0] = g_current[1] = -1;
	reset_params(0);
	reset_params(1);
	char path[1200], line[256];
	choice_path(path, sizeof path);
	FILE *const f = fopen(path, "r");
	if (!f) {
		return;
	}
	while (fgets(line, sizeof line, f)) {
		char a[64], b[64];
		double v;
		if (sscanf(line, "effect %63s", a) == 1 || sscanf(line, "screen %63s", a) == 1) {
			/* the effect's own kind decides its place (an older file's `effect crt` is the screen shader now) */
			int const i = bust_shaders_find(a);
			if (i >= 0) {
				int const kind = bust_shader_kind_of(&g_def[i]); g_current[kind] = i; reset_params(kind);
			}
		} else if (sscanf(line, "param %63s %63s %lf", a, b, &v) == 3) {
			for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
				if (g_current[kind] < 0 || strcmp(a, g_def[g_current[kind]].id)) {
					continue;
				}
				bust_shader_def const *const d = &g_def[g_current[kind]];
				for (int k = 0; k < d->params; k++) {
					if (strcmp(d->param[k].id, b)) {
						continue;
					}
					int best = 0;
					for (int i = 1; i < d->param[k].count; i++) {
						if (fabs(d->param[k].value[i] - v) < fabs(d->param[k].value[best] - v)) {
							best = i;
						}
					}
					g_param[kind][k] = best;
				}
			}
		}
	}
	fclose(f);
}

int bust_shaders_scan(void)
{
	for (int i = 0; i < g_count; i++) {
		def_free(&g_def[i]);
	}
	g_count = 0;
	char dir[1200];
	snprintf(dir, sizeof dir, "%s/shaders", bust_content_engine_scripts());
	scan_dir(dir);
	for (int i = 0; i < bust_modfiles_count(); i++) {
		snprintf(dir, sizeof dir, "%s/shaders", bust_modfiles_dir(i));
		scan_dir(dir);
	}
	load_choice();
	g_gen++;
	return g_count;
}

int bust_shaders_count(void) { return g_count; }
bust_shader_def const *bust_shaders_get(int i) { return i >= 0 && i < g_count ? &g_def[i] : NULL; }

int bust_shaders_find(char const *const id)
{
	for (int i = 0; id && i < g_count; i++) {
		if (!strcmp(g_def[i].id, id)) {
			return i;
		}
	}
	return -1;
}

int bust_shaders_current_of(bust_shader_kind const kind) { return kind >= 0 && kind < BUST_SHADER_KINDS ? g_current[kind] : -1; }
int bust_shaders_current(void) { return g_current[BUST_SHADER_SCENE]; }

static void choose(int const kind, int const i)
{
	if (i == g_current[kind]) {
		return;
	}
	g_current[kind] = i;
	reset_params(kind);
	save_choice();
	g_gen++;
}

void bust_shaders_choose(int const i)
{
	if (i < 0 || i >= g_count) {
		choose(BUST_SHADER_SCENE, -1);
	} else {
		choose(bust_shader_kind_of(&g_def[i]), i);
	}
}

void bust_shaders_choose_off(bust_shader_kind kind)
{
	if (kind >= 0 && kind < BUST_SHADER_KINDS) {
		choose(kind, -1);
	}
}

int bust_shaders_param_of(bust_shader_kind kind, int const k)
{
	return kind >= 0 && kind < BUST_SHADER_KINDS && k >= 0 && k < BUST_GL_FX_PARAMS ? g_param[kind][k] : 0;
}

void bust_shaders_set_param_of(bust_shader_kind kind, int k, int v)
{
	if (kind < 0 || kind >= BUST_SHADER_KINDS || g_current[kind] < 0 || k < 0 || k >= g_def[g_current[kind]].params) {
		return;
	}
	int const n = g_def[g_current[kind]].param[k].count;
	if (v < 0 || v >= n) {
		v = ((v % n) + n) % n;
	}
	if (g_param[kind][k] == v) {
		return;
	}
	g_param[kind][k] = v;
	save_choice();
	g_gen++;
}

int bust_shaders_param(int k) { return bust_shaders_param_of(BUST_SHADER_SCENE, k); }
void bust_shaders_set_param(int k, int const v) { bust_shaders_set_param_of(BUST_SHADER_SCENE, k, v); }

/* One kind's effect on the back end: OpenGL compiles the GLSL, Vulkan takes the SPIR-V build. */
static bool be_on(bust_gl const *const gl, struct bust_vk const *vk, bool screen)
{
	if (gl) {
		return screen ? bust_gl_screen_effect_on(gl) : bust_gl_effect_on(gl);
	}
#ifdef BUST_VULKAN
	if (vk) {
		return screen ? bust_vk_screen_effect_on(vk) : bust_vk_effect_on(vk);
	}
#endif
	(void)vk;
	return false;
}

static void be_params(bust_gl *const gl, struct bust_vk *vk, bool screen, f32 const *const p, int n)
{
	if (gl) {
		if (screen) {
			bust_gl_set_screen_effect_params(gl, p, n);
		} else {
			bust_gl_set_effect_params(gl, p, n);
		}
		return;
	}
#ifdef BUST_VULKAN
	if (vk) {
		if (screen) {
			bust_vk_set_screen_effect_params(vk, p, n);
		} else {
			bust_vk_set_effect_params(vk, p, n);
		}
	}
#endif
	(void)vk;
}

static bool be_set(bust_gl *gl, struct bust_vk *vk, bool screen, bust_shader_def const *const d, bust_gl_effect const *fx, char *err, size_t n)
{
	if (gl) {
		return screen ? bust_gl_set_screen_effect(gl, fx, err, n) : bust_gl_set_effect(gl, fx, err, n);
	}
#ifdef BUST_VULKAN
	if (vk) {
		bust_vk_effect vfx;
		memset(&vfx, 0, sizeof vfx);
		if (d && fx) {
			vfx.shade = d->spv[0]; vfx.shade_words = d->spv_words[0];
			vfx.post = d->spv[1]; vfx.post_words = d->spv_words[1];
			vfx.screen = d->spv[2]; vfx.screen_words = d->spv_words[2];
			vfx.params = fx->params;
			for (int k = 0; k < fx->params && k < BUST_VK_FX_PARAMS; k++) {
				vfx.param[k] = fx->param[k];
			}
		}
		bust_vk_effect const *const use = d && fx ? &vfx : NULL;
		return screen ? bust_vk_set_screen_effect(vk, use, err, n) : bust_vk_set_effect(vk, use, err, n);
	}
#endif
	(void)vk; (void)d;
	return true;
}

void bust_shaders_forget_backend(void) { g_applied_gl = NULL; }

bool bust_shaders_runs(int i)
{
	if (i < 0 || i >= g_count || !g_available) {
		return false;
	}
	if (!g_vulkan) {
		return true;
	}
	bust_shader_def const *d = &g_def[i];
	return d->spv[0] || d->spv[1] || d->spv[2];
}

void bust_shaders_sync(bust_gl *gl, struct bust_vk *vk, f64 const seconds)
{
#ifndef BUST_VULKAN
	vk = NULL;
#endif
	if (gl) {
		vk = NULL;
	}
	void const *be = gl ? (void const *)gl : (void const *)vk;
	g_es2 = gl && bust_gl_is_es2(gl);   /* OpenGL ES 2.0 runs no effect (its shading language is the older one) */
	if (g_es2) {
		be = NULL;
	}
	g_available = be != NULL;
	g_vulkan = vk != NULL;
	if (!be) {
		g_applied_gl = NULL; return;
	}
	if (be != g_applied_gl || g_gen != g_applied_gen) {
		bool const same_gl = be == g_applied_gl;
		g_applied_gl = be;
		g_applied_gen = g_gen;
		for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
			bool const screen = kind == BUST_SHADER_SCREEN;
			bust_gl_effect fx = { 0 };
			bust_shader_def const *d = g_current[kind] >= 0 ? &g_def[g_current[kind]] : NULL;
			/* under Vulkan an effect without its build stays the choice and is off */
			bool const runs = d && bust_shaders_runs(g_current[kind]);
			if (d) {
				fx.shade = d->shade;
				fx.post = d->post;
				fx.screen = d->screen;
				fx.params = d->params;
				for (int k = 0; k < d->params; k++) {
					fx.param_name[k] = d->param[k].id; fx.param[k] = d->param[k].value[g_param[kind][k]];
				}
			}
			/* a parameter's change alone: the uniforms, no compile (the effect stays the one compiled for this choice) */
			if (same_gl && runs && be_on(gl, vk, screen) && g_compiled[kind] == g_current[kind]) {
				be_params(gl, vk, screen, fx.param, fx.params);
				continue;
			}
			char err[600] = "";
			if (!be_set(gl, vk, screen, runs ? d : NULL, runs ? &fx : NULL, err, sizeof err)) {
				bust_errorf("shaders: %s: %s\n", g_def[g_current[kind]].id, err);
				g_current[kind] = -1;
				reset_params(kind);
				g_compiled[kind] = -1;
			} else {
				g_compiled[kind] = runs ? g_current[kind] : -1;
				if (runs) {
					printf("shaders: %s on (%s shader)\n", d->id, screen ? "screen" : "scene");
				} else if (d) {
					printf("shaders: %s has no Vulkan build (tools/vk_effect.py): off under Vulkan\n", d->id);
				}
			}
		}
	}
	if (gl) {
		bust_gl_set_time(gl, (f32)seconds);
	}
#ifdef BUST_VULKAN
	if (vk) {
		bust_vk_set_time(vk, (f32)seconds);
	}
#endif
}

bool bust_shaders_available(void) { return g_available; }

u32 bust_shaders_fold(u32 h)
{
	bool const back[2] = { g_available, g_es2 };
	h = bust_fnv(h, &g_count, sizeof g_count);
	h = bust_fnv(h, g_def, (size_t)g_count * sizeof g_def[0]);
	h = bust_fnv(h, g_current, sizeof g_current);
	h = bust_fnv(h, g_param, sizeof g_param);
	return bust_fnv(h, back, sizeof back);
}

int bust_shaders_page_rows(bust_page_row *const rows, int const max, char *const title, int const title_size)
{
	if (title) {
		snprintf(title, (size_t)title_size, "SHADERS");
	}
	int n = 0;
	if (!g_available && n < max) {
		memset(&rows[n], 0, sizeof rows[n]);
		rows[n].setting = -1;
		rows[n].kind = BUST_PAGE_HEADER;
		snprintf(rows[n].label, sizeof rows[n].label, g_es2 ? "NEEDS OPENGL ES 3.0, OPENGL 3.3 OR VULKAN" : "NEEDS THE OPENGL OR VULKAN RENDERER");
		n++;
	}
	/* the categories by their own names (the page is the shaders' already); what each is, on its OFF row's help */
	static char const *const head[BUST_SHADER_KINDS] = { "SCENE", "SCREEN" };
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		if (n < max) {
			bust_page_row *const h = &rows[n++];
			memset(h, 0, sizeof *h);
			h->setting = -1;
			h->kind = BUST_PAGE_HEADER;
			snprintf(h->label, sizeof h->label, "%s", head[kind]);
		}
		for (int i = -1; i < g_count; i++) {
			if (n >= max) {
				break;
			}
			if (i >= 0 && (int)bust_shader_kind_of(&g_def[i]) != kind) {
				continue;
			}
			bust_page_row *const r = &rows[n++];
			memset(r, 0, sizeof *r);
			r->setting = -1;
			r->kind = BUST_PAGE_ACTION;
			r->choice = true;   /* the shader in force is the kind's value: a tap picks it, as a tap steps a value */
			r->enabled = i < 0 || !g_vulkan || bust_shaders_runs(i);   /* under Vulkan: an effect with its SPIR-V build */
			r->marked = i == g_current[kind];
			snprintf(r->label, sizeof r->label, "%s", i < 0 ? "OFF" : g_def[i].name);
			if (i < 0) {
				snprintf(r->action, sizeof r->action, kind == BUST_SHADER_SCREEN ? "shader_soff" : "shader_off");
				snprintf(r->help, sizeof r->help, kind == BUST_SHADER_SCREEN ? "SCREEN OFF" : "SCENE OFF");
			} else {
				snprintf(r->action, sizeof r->action, "shader_%d", i % BUST_SHADERS_MAX);
			}
		}
	}
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		if (g_current[kind] < 0) {
			continue;
		}
		bust_shader_def const *const d = &g_def[g_current[kind]];
		if (d->params && n < max) {
			bust_page_row *const h = &rows[n++];
			memset(h, 0, sizeof *h);
			h->setting = -1;
			h->kind = BUST_PAGE_HEADER;
			snprintf(h->label, sizeof h->label, "%s", d->name);
		}
		for (int k = 0; k < d->params && n < max; k++) {
			bust_page_row *const r = &rows[n++];
			memset(r, 0, sizeof *r);
			r->setting = -1;
			r->kind = BUST_PAGE_OPTION;
			r->enabled = true;
			snprintf(r->label, sizeof r->label, "%s", d->param[k].label);
			snprintf(r->option, sizeof r->option, "shader_%c%d", kind == BUST_SHADER_SCREEN ? 'q' : 'p', k);
			r->choice_count = d->param[k].count;
			for (int c = 0; c < r->choice_count; c++) {
				snprintf(r->choices[c], sizeof r->choices[c], "%s", d->param[k].text[c]);
			}
		}
	}
	return n;
}

#if !(defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE))
/* A path the shell takes whole between double quotes. */
static bool quotable(char const *const p)
{
#ifdef _WIN32
	return !strpbrk(p, "\"%");
#else
	return !strpbrk(p, "\"$`\\");
#endif
}
#endif

int bust_shaders_build_vulkan(char const *const tool, char const *const mod_dir, bust_shader_build_fn const fn, void *const user)
{
	char dir[1100], line[1600];
	snprintf(dir, sizeof dir, "%.1000s/shaders", mod_dir);
	DIR *const dd = opendir(dir);
	if (!dd) {
		return 0;
	}
	struct dirent *e;
	char names[BUST_SHADERS_MAX * 2][64];
	int n = 0, built = 0;
	while ((e = readdir(dd)) != NULL && n < BUST_SHADERS_MAX * 2) {
		size_t const len = strlen(e->d_name);
		if (len < 5 || len >= sizeof names[0] || strcmp(e->d_name + len - 4, ".lua")) {
			continue;
		}
		snprintf(names[n++], sizeof names[0], "%s", e->d_name);
	}
	closedir(dd);
	if (!n) {
		return 0;
	}
	qsort(names, (size_t)n, sizeof names[0], name_cmp);
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
	(void)tool; (void)line; (void)built;
	if (fn) {
		fn(user, false, "the effects are not built for Vulkan on this system");
	}
	return -1;
#else
	FILE *const f = tool ? fopen(tool, "rb") : NULL;
	if (!f) {
		snprintf(line, sizeof line, "the effects are not built for Vulkan (OpenGL alone): %.1000s is not there", tool ? tool : "tools/vk_effect.py");
		if (fn) {
			fn(user, false, line);
		}
		return -1;
	}
	fclose(f);
	if (!quotable(tool) || !quotable(dir)) {
		if (fn) {
			fn(user, false, "the effects are not built for Vulkan (OpenGL alone): a path holds a quote or a shell character");
		}
		return -1;
	}
	for (int i = 0; i < n; i++) {
		char cmd[2600];
		snprintf(cmd, sizeof cmd, "python3 \"%.1000s\" \"%.1100s/%.63s\"", tool, dir, names[i]);
		fflush(stdout);
		if (system(cmd) == 0) {
			built++;
		} else {
			snprintf(line, sizeof line, "shaders/%.63s is not built for Vulkan (OpenGL alone): the tool failed (it needs python3 and glslc)", names[i]);
			if (fn) {
				fn(user, false, line);
			}
		}
	}
	return built;
#endif
}
