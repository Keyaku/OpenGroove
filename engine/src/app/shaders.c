/* shaders.c — see shaders.h. */
#include "shaders.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <pthread.h>
#include <time.h>

#include "lua.h"

#include "../gfx/gfx.h"
#include "../script/content.h"
#include "../script/mod_files.h"
#include "../script/script.h"
#ifdef BUST_VULKAN
#include "../gfx/gfx_vk.h"
#include "../gfx/vk_fx.h"
#endif
#include "options.h"
#include "paths.h"
#include "settings_console.h"
#include "translate.h"

_Static_assert(BUST_SHADER_PARTS == BUST_PART_EFFECTS + 1, "the outline's widths are by gfx.h bust_gfx_part");

static bust_shader_def *g_def;   /* g_count of them */
static int g_count;
static int g_current[BUST_SHADER_KINDS] = { -1, -1 };   /* each kind's chosen effect */
static int g_param[BUST_SHADER_KINDS][BUST_GL_FX_PARAMS];   /* the chosen effects' parameters (an index into each one's values) */
/* every effect's parameters as the player left them, by definition: kept while it is off and across runs (shaders.txt),
 * a parameter never set its default; g_set: set by the player, so saved */
static int g_keep[BUST_SHADERS_MAX][BUST_GL_FX_PARAMS];
static bool g_set[BUST_SHADERS_MAX][BUST_GL_FX_PARAMS];
static unsigned g_gen = 1;            /* bumped by every change of the choice */
static unsigned g_applied_gen;
static void const *g_applied_gl;   /* the back end the effects were applied to: a bust_gl or a bust_vk */
static int g_compiled[BUST_SHADER_KINDS] = { -2, -2 };   /* the effect each kind's programs were made for */
static bool g_available;
static bool g_es2;                 /* the last sync's back end was OpenGL ES 2.0 */
static bool g_ps1;                 /* the PS1 graphics types are in force (bust_shaders_enforce): no effect runs */
static bool g_wait;                /* a kind's builds are being made on their thread: the next sync looks again */
static bool g_blocking;            /* bust_shaders_set_blocking: the next sync that sets the effects waits for them */
static unsigned g_scan;            /* bumped by every reading of the files: a build of an older text is not this choice's */
static bust_gl *g_state_gl;        /* the last sync's back end, which bust_shaders_set_state hands the state to */
static struct bust_vk *g_state_vk;
static f32 g_state[BUST_GL_FX_STATE];

static void def_free(bust_shader_def *const d)
{
	bust_free(d->shade);
	bust_free(d->post);
	bust_free(d->screen);
	bust_free(d->vertex);
	bust_free(d->outline.code);
	for (int k = 0; k < BUST_GL_FX_BUFFERS; k++) {
		bust_free(d->buf[k].code);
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

/* Whether fx_<id> is a name the engine gives every stage: a built-in (gfx_gl.c's and the Vulkan shaders' declarations) or
 * one of the library's (gfx_gl.h bust_gl_fx_lib), as a whole word. A parameter of that id would not compile. */
static bool engine_name(char const *const id)
{
	static char const *const builtin[] = { "time", "state_", "part", "light", "src", "scene", "depth", "src_size", "out_size",
		"shade", "post", "screen", "view_" };
	for (size_t k = 0; k < sizeof builtin / sizeof builtin[0]; k++) {
		if (!strcmp(id, builtin[k])) {
			return true;
		}
	}
	char want[40];
	snprintf(want, sizeof want, "fx_%s", id);
	size_t const n = strlen(want);
	for (char const *at = strstr(bust_gl_fx_lib(), want); at; at = strstr(at + 1, want)) {
		char const c = at[n];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
			return true;
		}
	}
	return false;
}

/* An effect's `outline` table (shaders.h bust_shader_def.outline): the parts' widths by name (stage, dancers, companions,
 * figures: both), each a number or a parameter's id; `colour = { r, g, b }` (0..1; black without); `code`, GLSL of its
 * own. False, reported, when a key or a value is not one of those. */
static bool load_outline(lua_State *const L, int const t, char const *const dir, char const *const stem, bust_shader_def *const d)
{
	static struct { char const *name; int first, last; } const part[] = {
		{ "stage", BUST_PART_STAGE, BUST_PART_STAGE }, { "dancers", BUST_PART_DANCER1, BUST_PART_DANCER2 },
		{ "companions", BUST_PART_COMPANION1, BUST_PART_COMPANION2 }, { "figures", BUST_PART_DANCER1, BUST_PART_COMPANION2 },
	};
	for (int i = 0; i < BUST_SHADER_PARTS; i++) {
		d->outline.param[i] = -1;
	}
	bool ok = true;
	for (size_t k = 0; k < sizeof part / sizeof part[0]; k++) {
		lua_getfield(L, t, part[k].name);
		int param = -1;
		f32 width = 0.0f;
		bool given = !lua_isnil(L, -1);
		if (lua_type(L, -1) == LUA_TNUMBER) {
			width = (f32)lua_tonumber(L, -1);
		} else if (lua_type(L, -1) == LUA_TSTRING) {
			for (int j = 0; j < d->params; j++) {
				if (!strcmp(d->param[j].id, lua_tostring(L, -1))) {
					param = j;
				}
			}
			if (param < 0) {
				bust_errorf("shaders: %s/%s.lua: outline: %s = \"%s\" names no parameter\n", dir, stem, part[k].name, lua_tostring(L, -1));
				ok = false;
			}
		} else if (given) {
			bust_errorf("shaders: %s/%s.lua: outline: %s is a width (a number) or a parameter's id\n", dir, stem, part[k].name);
			ok = false;
		}
		lua_pop(L, 1);
		for (int p = part[k].first; given && ok && p <= part[k].last; p++) {
			d->outline.width[p] = width; d->outline.param[p] = param;
			d->outline.on = true;
		}
	}
	lua_getfield(L, t, "colour");
	for (int i = 0; i < 3 && lua_istable(L, -1); i++) {
		lua_rawgeti(L, -1, i + 1);
		f32 const c = lua_isnumber(L, -1) ? (f32)lua_tonumber(L, -1) : 0.0f;
		d->outline.rgb[i] = c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
	d->outline.code = field_glsl(L, t, "code", dir);
	if (ok && !d->outline.on) {
		bust_errorf("shaders: %s/%s.lua: outline: no part given a width (stage, dancers, companions, figures)\n", dir, stem);
		ok = false;
	}
	return ok;
}

/* One definition from `<dir>/<stem>.lua`: a table { name, description, params = { { id, label, values, labels, default } },
 * shade / shade_file, post / post_file }. */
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
				if (engine_name(p->id)) {
					bust_errorf("shaders: %s/%s.lua: parameter %d: fx_%s is the engine's; give it another id\n", dir, stem, k, p->id);
					continue;
				}
				d->params++;
			}
		}
		lua_pop(L, 1);
		lua_getfield(L, t, "requires");
		if (lua_istable(L, -1)) {
			int const rt = lua_gettop(L);
			lua_pushnil(L);
			while (lua_next(L, rt)) {
				char const *const name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : NULL;
				char const *const value = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
				int const row = name ? bust_option_find(name) : -1;
				if (row < 0 || !value || d->reqs >= BUST_SHADER_REQS) {
					bust_errorf("shaders: %s/%s.lua: requires: '%s' is no SYSTEM row with a value (or past %d)\n", dir, stem, name ? name : "?",
						BUST_SHADER_REQS);
				} else {
					int k = d->reqs++;   /* in the rows' order */
					for (; k > 0 && d->req[k - 1].row > row; k--) {
						d->req[k] = d->req[k - 1];
					}
					d->req[k].row = row;
					snprintf(d->req[k].value, sizeof d->req[k].value, "%s", value);
				}
				lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);
		d->shade = field_glsl(L, t, "shade", dir);
		d->post = field_glsl(L, t, "post", dir);
		d->screen = field_glsl(L, t, "screen", dir);
		d->vertex = field_glsl(L, t, "vertex", dir);
		lua_getfield(L, t, "outline");
		if (lua_istable(L, -1)) {
			ok = load_outline(L, lua_gettop(L), dir, stem, d);
		}
		lua_pop(L, 1);
		lua_getfield(L, t, "buffers");
		if (lua_istable(L, -1)) {
			int const bt = lua_gettop(L);
			for (int k = 1; k <= BUST_GL_FX_BUFFERS + 1; k++) {   /* one past the most: refused below */
				if (!ok) {
					break;
				}
				lua_rawgeti(L, bt, k);
				if (!lua_istable(L, -1)) {
					lua_pop(L, 1); break;
				}
				int const e = lua_gettop(L);
				char id[24] = "";
				field_text(L, e, "id", id, sizeof id);
				lua_getfield(L, e, "scale");
				f32 const scale = lua_isnumber(L, -1) ? (f32)lua_tonumber(L, -1) : 1.0f;
				lua_pop(L, 1);
				char *const code = field_glsl(L, e, "code", dir);
				char when[24] = "";
				field_text(L, e, "when", when, sizeof when);
				int when_k = -1;
				for (int j = 0; j < d->params; j++) {
					if (when[0] && !strcmp(d->param[j].id, when)) {
						when_k = j;
					}
				}
				if (when[0] && when_k < 0) {
					bust_errorf("shaders: %s/%s.lua: buffer %d: when = \"%s\" names no parameter (the pass always runs)\n", dir, stem, k, when);
				}
				lua_pop(L, 1);
				bool clash = engine_name(id);
				for (int j = 0; j < d->params; j++) {
					clash = clash || !strcmp(d->param[j].id, id);
				}
				for (int j = 0; j < d->buffers; j++) {
					clash = clash || !strcmp(d->buf[j].id, id);
				}
				if (d->buffers >= BUST_GL_FX_BUFFERS || !ident(id) || clash || !code || !(scale > 0.0f && scale <= 1.0f)) {
					bust_errorf("shaders: %s/%s.lua: buffer %d needs an id of its own (letters, digits, _; not a parameter's or the engine's), code "
						"and a scale over 0 up to 1 (%d at most)\n", dir, stem, k, BUST_GL_FX_BUFFERS);
					bust_free(code);
					ok = false;
					break;
				}
				snprintf(d->buf[d->buffers].id, sizeof d->buf[0].id, "%s", id);
				d->buf[d->buffers].scale = scale;
				d->buf[d->buffers].code = code;
				d->buf[d->buffers].when = when_k;
				d->buffers++;
			}
		}
		lua_pop(L, 1);
		if (ok && d->buffers && !d->post && !d->screen) {
			bust_errorf("shaders: %s/%s.lua: buffers need a post or a screen stage to read them\n", dir, stem); ok = false;
		}
		if (ok && !d->shade && !d->post && !d->screen && !d->vertex && !d->outline.on) {
			bust_errorf("shaders: %s/%s.lua: no stage (vertex, shade, post, an outline, or screen)\n", dir, stem); ok = false;
		} else if (ok && d->screen && (d->shade || d->post || d->vertex || d->outline.on)) {
			bust_errorf("shaders: %s/%s.lua: a screen shader has the screen stage alone (the others are a scene shader's)\n", dir, stem);
			ok = false;
		}
	}
	bust_script_destroy(s);
	if (!ok) {
		def_free(d);
	}
	return ok;
}

static int name_cmp(void const *const a, void const *const b) { return strcmp((char const *)a, (char const *)b); }

static void scan_dir(char const *const dir, int const root)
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
		d.root = root;
		int const at = bust_shaders_find(d.id);
		if (at >= 0) {
			def_free(&g_def[at]); g_def[at] = d; continue;
		}
		if (g_count >= BUST_SHADERS_MAX) {
			def_free(&d); continue;
		}
		bust_shader_def *const more = bust_realloc(g_def, (size_t)(g_count + 1) * sizeof *more);
		if (!more) {
			def_free(&d); continue;
		}
		g_def = more;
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
	fprintf(f, "# shader effects (EXTRA > SHADERS): the scene shader, the screen shader, then every effect's parameters as set\n");
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		if (g_current[kind] >= 0) {
			fprintf(f, "%s %s\n", kind == BUST_SHADER_SCREEN ? "screen" : "effect", g_def[g_current[kind]].id);
		}
	}
	for (int i = 0; i < g_count; i++) {
		bust_shader_def const *const d = &g_def[i];
		for (int k = 0; k < d->params; k++) {
			if (g_set[i][k]) {
				fprintf(f, "param %s %s %g\n", d->id, d->param[k].id, (double)d->param[k].value[g_keep[i][k]]);
			}
		}
	}
	fclose(f);
}

/* A kind's parameters from its chosen effect's, as the player left them. */
static void reset_params(int kind)
{
	for (int k = 0; k < BUST_GL_FX_PARAMS; k++) {
		g_param[kind][k] = g_current[kind] >= 0 && k < g_def[g_current[kind]].params ? g_keep[g_current[kind]][k] : 0;
	}
}

static void load_choice(void)
{
	g_current[0] = g_current[1] = -1;
	for (int i = 0; i < g_count; i++) {
		for (int k = 0; k < BUST_GL_FX_PARAMS; k++) {
			g_keep[i][k] = k < g_def[i].params ? g_def[i].param[k].def : 0;
			g_set[i][k] = false;
		}
	}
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
				g_current[bust_shader_kind_of(&g_def[i])] = i;
			}
		} else if (sscanf(line, "param %63s %63s %lf", a, b, &v) == 3) {   /* any effect's, chosen or not */
			int const i = bust_shaders_find(a);
			bust_shader_def const *const d = i >= 0 ? &g_def[i] : NULL;
			for (int k = 0; d && k < d->params; k++) {
				if (strcmp(d->param[k].id, b)) {
					continue;
				}
				int best = 0;
				for (int c = 1; c < d->param[k].count; c++) {
					if (fabs(d->param[k].value[c] - v) < fabs(d->param[k].value[best] - v)) {
						best = c;
					}
				}
				g_keep[i][k] = best;
				g_set[i][k] = true;
			}
		}
	}
	fclose(f);
	reset_params(0);
	reset_params(1);
}

int bust_shaders_scan(void)
{
	for (int i = 0; i < g_count; i++) {
		def_free(&g_def[i]);
	}
	g_count = 0;
	char dir[1200];
	snprintf(dir, sizeof dir, "%s/shaders", bust_content_engine_scripts());
	scan_dir(dir, -1);
	for (int i = 0; i < bust_modfiles_count(); i++) {
		snprintf(dir, sizeof dir, "%s/shaders", bust_modfiles_dir(i));
		scan_dir(dir, i);
	}
	load_choice();
	g_gen++;
	g_scan++;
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

/* ── What an effect needs ─────────────────────────────────────────────────────────────────────────────────────────── */

static char g_notice[4][72];
static bool g_notice_on;

static void notice(char const *const a, char const *const b, char const *const c, char const *const d)
{
	snprintf(g_notice[0], sizeof g_notice[0], "%s", a ? a : "");
	snprintf(g_notice[1], sizeof g_notice[1], "%s", b ? b : "");
	snprintf(g_notice[2], sizeof g_notice[2], "%s", c ? c : "");
	snprintf(g_notice[3], sizeof g_notice[3], "%s", d ? d : "");
	g_notice_on = true;
}

bool bust_shaders_take_notice(char lines[4][72])
{
	if (!g_notice_on) {
		return false;
	}
	memcpy(lines, g_notice, sizeof g_notice);
	g_notice_on = false;
	return true;
}

/* "DEPTH: REFINED" in the language: the row's label and the value as written, in capitals. */
static void req_text(bust_shader_def const *const d, int const k, char *const out, size_t const n)
{
	char v[32];
	char const *const value = d->req[k].value;
	size_t j = 0;
	for (; value[j] && j + 1 < sizeof v; j++) {
		v[j] = value[j] >= 'a' && value[j] <= 'z' ? (char)(value[j] - 'a' + 'A') : value[j];
	}
	v[j] = 0;
	char label[64];
	snprintf(label, sizeof label, "%s", bust_tr(bust_option_label(d->req[k].row)));
	snprintf(out, n, "%s: %s", label, bust_tr(v));
}

/* The requirements `which` (a bit each; all of them: ~0u) as a list, "DEPTH: REFINED, VERTEX PRECISION: PRECISE". */
static void req_list(bust_shader_def const *const d, unsigned const which, char *const out, size_t const n)
{
	size_t k = 0;
	out[0] = 0;
	for (int r = 0; r < d->reqs; r++) {
		if (!(which & (1u << r))) {
			continue;
		}
		char t[96];
		req_text(d, r, t, sizeof t);
		int const w = snprintf(out + k, k < n ? n - k : 0, "%s%s", k ? ", " : "", t);
		if (w > 0) {
			k += (size_t)w;
		}
	}
}

bool bust_shaders_pick(struct bust_settings *const s, int const i)
{
	if (i < 0 || i >= g_count) {
		bust_shaders_choose(i);
		return true;
	}
	bust_shader_def const *const d = &g_def[i];
	unsigned locked = 0, changed = 0;
	for (int r = 0; r < d->reqs; r++) {
		if (!bust_settings_row_is(s, d->req[r].row, d->req[r].value) && bust_settings_row_locked(s, d->req[r].row)) {
			locked |= 1u << r;
		}
	}
	char list[200];
	if (locked) {   /* none set: the effect stays off */
		req_list(d, locked, list, sizeof list);
		notice(d->name, bust_tr_text("shaders.cannot"), list, bust_tr_text("shaders.locked"));
		return false;
	}
	for (int r = 0; r < d->reqs; r++) {
		int const got = bust_settings_row_set(s, d->req[r].row, d->req[r].value);
		if (got > 0) {
			changed |= 1u << r;
		} else if (got < 0) {
			bust_errorf("shaders: %s: the SYSTEM row %s has no value '%s'\n", d->id, bust_option_name(d->req[r].row), d->req[r].value);
		}
	}
	bust_shaders_choose(i);
	if (changed) {
		req_list(d, changed, list, sizeof list);
		notice(d->name, bust_tr_text("shaders.set_for_it"), list, NULL);
	}
	return true;
}

void bust_shaders_enforce(struct bust_settings const *const s)
{
	/* the console had no programmable shading: under its types the choice stays and nothing runs, nothing is checked */
	g_ps1 = s && bust_settings_ps1_look(s);
	if (g_ps1) {
		return;
	}
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		int const i = g_current[kind];
		if (i < 0 || !s) {
			continue;
		}
		bust_shader_def const *const d = &g_def[i];
		unsigned unmet = 0;
		for (int r = 0; r < d->reqs; r++) {
			if (!bust_settings_row_is(s, d->req[r].row, d->req[r].value)) {
				unmet |= 1u << r;
			}
		}
		if (unmet) {
			char list[200];
			req_list(d, unmet, list, sizeof list);
			bust_infof("shaders: %s turned off: it needs %s\n", d->id, list);
			notice(d->name, bust_tr_text("shaders.turned_off"), list, NULL);
			choose(kind, -1);
		}
	}
}

char const *bust_shaders_needing(int const row)
{
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		int const i = g_current[kind];
		for (int r = 0; i >= 0 && r < g_def[i].reqs; r++) {
			if (g_def[i].req[r].row == row) {
				return g_def[i].name;
			}
		}
	}
	return NULL;
}

int bust_shaders_by_name(char const *const label)
{
	for (int i = 0; label && i < g_count; i++) {
		if (!strcmp(g_def[i].name, label)) {
			return i;
		}
	}
	return -1;
}

void bust_shaders_help(int const i, char *const out, size_t const n)
{
	if (n) {
		out[0] = 0;
	}
	if (i < 0 || i >= g_count) {
		return;
	}
	bust_shader_def const *const d = &g_def[i];
	char list[200];
	req_list(d, ~0u, list, sizeof list);
	snprintf(out, n, "%s%s%s%s%s", bust_tr_sentence(d->description), d->description[0] && d->reqs ? "\n" : "", d->reqs ? bust_tr_text("shaders.needs") : "",
		d->reqs ? " " : "", list);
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
	g_keep[g_current[kind]][k] = v;
	g_set[g_current[kind]][k] = true;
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

#ifdef BUST_VULKAN
/* An effect as the Vulkan back end takes it: the same stages and names as OpenGL's (gfx_vk.h bust_vk_effect). */
static void vk_effect_of(bust_shader_def const *const d, bust_gl_effect const *const fx, bust_vk_effect *const vfx)
{
	memset(vfx, 0, sizeof *vfx);
	vfx->shade = fx->shade; vfx->post = fx->post; vfx->screen = fx->screen;
	vfx->vertex = fx->vertex; vfx->outline = fx->outline;
	vfx->depth = bust_gl_fx_uses_depth(d->post);
	vfx->buffers = fx->buffers;
	for (int k = 0; k < fx->buffers && k < BUST_VK_FX_BUFFERS; k++) {
		vfx->buf_id[k] = fx->buf_id[k]; vfx->buf_code[k] = fx->buf_code[k];
		vfx->buf_when[k] = fx->buf_when[k]; vfx->buf_scale[k] = fx->buf_scale[k];
		vfx->depth = vfx->depth || (d->post && bust_gl_fx_uses_depth(d->buf[k].code));
	}
	vfx->params = fx->params;
	for (int k = 0; k < fx->params && k < BUST_VK_FX_PARAMS; k++) {
		vfx->param_name[k] = fx->param_name[k]; vfx->param[k] = fx->param[k];
	}
}
#endif

static bool be_set(bust_gl *gl, struct bust_vk *vk, bool screen, bust_shader_def const *const d, bust_gl_effect const *fx, char *err, size_t n)
{
	if (gl) {
		return screen ? bust_gl_set_screen_effect(gl, fx, err, n) : bust_gl_set_effect(gl, fx, err, n);
	}
#ifdef BUST_VULKAN
	if (vk) {
		bust_vk_effect vfx;
		if (d && fx) {
			vk_effect_of(d, fx, &vfx);
		}
		bust_vk_effect const *const use = d && fx ? &vfx : NULL;
		return screen ? bust_vk_set_screen_effect(vk, use, err, n) : bust_vk_set_effect(vk, use, err, n);
	}
#endif
	(void)vk; (void)d;
	return true;
}

/* ── A Vulkan effect's builds, made on a thread ──
 * Compiling an effect's GLSL takes the compiler from a tenth of a second (a desktop) to most of a second (a handheld's
 * small cores) the first time on a machine (shc.h), so the builds are made on a thread and the effect is set when they
 * are ready (bust_shaders_sync looks each pass; a round's loading page waits: bust_shaders_busy). Later the builds come
 * from the disk cache (vk_fx.h), on the same thread. */
enum { SET_FAILED, SET_OK, SET_PENDING };

#ifdef BUST_VULKAN
enum { JOB_STRINGS = 5 + 2 * BUST_VK_FX_BUFFERS + BUST_VK_FX_PARAMS };
typedef struct {
	bool running;              /* the thread was started and is not joined yet */
	int def;                   /* which effect, of which reading of the files */
	unsigned scan;
	bool screen;
	bust_vk_effect fx;         /* the effect, its text the job's own copy (a reload frees the definitions') */
	char *own[JOB_STRINGS];
	int owned;
	bust_vk_fx_built built;
	bool ok;
	char err[600];
	atomic_bool done;
	pthread_t thread;
} fx_job;
static fx_job g_job[BUST_SHADER_KINDS];

static char const *job_keep(fx_job *const j, char const *const text)
{
	if (!text || j->owned == JOB_STRINGS) {
		return NULL;
	}
	size_t const n = strlen(text) + 1;
	char *const copy = bust_alloc(n);
	if (copy) {
		memcpy(copy, text, n);
		j->own[j->owned++] = copy;
	}
	return copy;
}

static void *job_run(void *const arg)
{
	fx_job *const j = arg;
	j->ok = bust_vk_fx_build_all(&j->fx, j->screen, &j->built, j->err, sizeof j->err);
	atomic_store(&j->done, true);
	return NULL;
}

/* What a job held, once its thread is joined (or was never started). */
static void job_free(fx_job *const j)
{
	bust_vk_fx_built_free(&j->built);
	for (int k = 0; k < j->owned; k++) {
		bust_free(j->own[k]);
	}
	memset(j, 0, sizeof *j);
}

/* The thread joined (waited for when it is still at it) and the job freed. */
static void job_end(fx_job *const j)
{
	if (j->running) {
		pthread_join(j->thread, NULL);
		job_free(j);
	}
}

static bool job_begin(fx_job *const j, int const kind, bust_shader_def const *const d, bust_gl_effect const *const fx)
{
	memset(j, 0, sizeof *j);
	j->def = g_current[kind];
	j->scan = g_scan;
	j->screen = kind == BUST_SHADER_SCREEN;
	vk_effect_of(d, fx, &j->fx);
	bust_vk_effect *const e = &j->fx;
	e->shade = job_keep(j, e->shade); e->post = job_keep(j, e->post); e->screen = job_keep(j, e->screen);
	e->vertex = job_keep(j, e->vertex); e->outline = job_keep(j, e->outline);
	for (int k = 0; k < e->buffers; k++) {
		e->buf_id[k] = job_keep(j, e->buf_id[k]);
		e->buf_code[k] = job_keep(j, e->buf_code[k]);
	}
	for (int k = 0; k < e->params; k++) {
		e->param_name[k] = job_keep(j, e->param_name[k]);
	}
	atomic_store(&j->done, false);
	if (pthread_create(&j->thread, NULL, job_run, j) != 0) {
		job_free(j);
		return false;
	}
	j->running = true;
	return true;
}

/* A kind's chosen effect set on the Vulkan back end from builds made on its thread: SET_PENDING while they are being
 * made (the back end keeps what it had), then whether the effect is set. */
static int vk_set_built(struct bust_vk *const vk, int const kind, bust_shader_def const *const d, bust_gl_effect const *const fx,
	char *const err, size_t const n)
{
	fx_job *const j = &g_job[kind];
	bool const screen = kind == BUST_SHADER_SCREEN;
	if (j->running && (j->def != g_current[kind] || j->scan != g_scan)) {   /* another choice's: let it end, one thread a kind */
		if (!atomic_load(&j->done) && !g_blocking) {
			return SET_PENDING;
		}
		job_end(j);
	}
	if (!j->running && !job_begin(j, kind, d, fx)) {
		return be_set(NULL, vk, screen, d, fx, err, n) ? SET_OK : SET_FAILED;   /* no thread: compiled here */
	}
	if (!atomic_load(&j->done) && !g_blocking) {
		return SET_PENDING;
	}
	/* a scene shader is not set while a load's thread makes the meshes' pipelines: that would wait for it */
	if (!screen && !g_blocking && !bust_vk_effect_settable(vk)) {
		return SET_PENDING;
	}
	pthread_join(j->thread, NULL);
	bool ok = j->ok;
	if (!ok) {
		snprintf(err, n, "%s", j->err);
	} else {
		for (int k = 0; k < fx->params && k < BUST_VK_FX_PARAMS; k++) {   /* the parameters as they are now */
			j->fx.param[k] = fx->param[k];
		}
		ok = bust_vk_set_effect_built(vk, &j->fx, screen, &j->built, err, n);
	}
	job_free(j);
	return ok ? SET_OK : SET_FAILED;
}
#endif

/* ── An OpenGL effect's programs, linked on a thread ──
 * One job at a time (the one worker context, the one store of binaries: gfx_gl.h); a kind that wants its effect set
 * while another's programs are being linked waits for them. */
enum { GL_JOB_STRINGS = 5 + 2 * BUST_GL_FX_BUFFERS + BUST_GL_FX_PARAMS };
typedef struct {
	bool running;              /* the thread was started and is not joined yet */
	int kind, def;             /* which kind's effect, of which reading of the files */
	unsigned scan;
	int base;                  /* the back end's own programs it has yet to make, linked with the effect's (gfx_gl.h BUST_GL_BASE_*) */
	bust_gl_effect fx;         /* the effect, its text the job's own copy (a reload frees the definitions') */
	char *own[GL_JOB_STRINGS];
	int owned;
	bool ok;
	char err[600];
	f64 ms;                    /* the worker's time at it */
	atomic_bool done;
	pthread_t thread;
} gl_job;
static gl_job g_gl_job;
static bust_shaders_gl_worker g_gl_worker;
static bool g_gl_worker_set;

void bust_shaders_set_gl_worker(bust_shaders_gl_worker const *const w)
{
	g_gl_worker_set = w != NULL;
	if (w) {
		g_gl_worker = *w;
	}
}

static char const *gl_job_keep(gl_job *const j, char const *const text)
{
	if (!text || j->owned == GL_JOB_STRINGS) {
		return NULL;
	}
	size_t const n = strlen(text) + 1;
	char *const copy = bust_alloc(n);
	if (copy) {
		memcpy(copy, text, n);
		j->own[j->owned++] = copy;
	}
	return copy;
}

static f64 now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (f64)t.tv_sec * 1e3 + (f64)t.tv_nsec / 1e6;
}

static void *gl_job_run(void *const arg)
{
	gl_job *const j = arg;
	f64 const t0 = now_ms();
	if (g_gl_worker.current(true)) {
		j->ok = bust_gl_prebuild_effect(g_gl_worker.getproc, &j->fx, j->kind == BUST_SHADER_SCREEN, j->base, j->err, sizeof j->err);
		g_gl_worker.current(false);
		j->ms = now_ms() - t0;
	} else {
		j->ok = false;
		snprintf(j->err, sizeof j->err, "the worker's context cannot be taken");
	}
	atomic_store(&j->done, true);
	return NULL;
}

/* A job whose thread is joined, or never started: its context closed, what it kept freed. */
static void gl_job_free(gl_job *const j)
{
	g_gl_worker.close();
	bust_gl_binaries_drop();
	for (int k = 0; k < j->owned; k++) {
		bust_free(j->own[k]);
	}
	memset(j, 0, sizeof *j);
}

/* The thread joined (waited for when it is still at it) and the job freed. */
static void gl_job_end(gl_job *const j)
{
	if (j->running) {
		pthread_join(j->thread, NULL);
		gl_job_free(j);
	}
}

static bool gl_job_begin(gl_job *const j, bust_gl const *const gl, int const kind, bust_shader_def const *const d, bust_gl_effect const *const fx)
{
	if (!g_gl_worker.open(g_gl_worker.user)) {
		return false;
	}
	memset(j, 0, sizeof *j);
	j->kind = kind;
	j->def = g_current[kind];
	j->scan = g_scan;
	/* the hull where the effect draws the engine's outlines; a screen effect makes none of the scene's programs */
	j->base = kind == BUST_SHADER_SCREEN ? 0 : bust_gl_base_missing(gl) & (BUST_GL_BASE_MESHES | (d->outline.on ? BUST_GL_BASE_HULL : 0));
	j->fx = *fx;
	bust_gl_effect *const e = &j->fx;
	e->shade = gl_job_keep(j, e->shade); e->post = gl_job_keep(j, e->post); e->screen = gl_job_keep(j, e->screen);
	e->vertex = gl_job_keep(j, e->vertex); e->outline = gl_job_keep(j, e->outline);
	for (int k = 0; k < e->buffers; k++) {
		e->buf_id[k] = gl_job_keep(j, e->buf_id[k]);
		e->buf_code[k] = gl_job_keep(j, e->buf_code[k]);
	}
	for (int k = 0; k < e->params; k++) {
		e->param_name[k] = gl_job_keep(j, e->param_name[k]);
	}
	atomic_store(&j->done, false);
	if (pthread_create(&j->thread, NULL, gl_job_run, j) != 0) {
		gl_job_free(j);
		return false;
	}
	j->running = true;
	return true;
}

/* A kind's chosen effect set on the OpenGL back end from programs linked on the worker: SET_PENDING while they are
 * being linked (the back end keeps what it had), then whether the effect is set. Set from their text here where there is
 * no worker, and by a blocking sync. */
static int gl_set_built(bust_gl *const gl, int const kind, bust_shader_def const *const d, bust_gl_effect const *const fx, char *const err,
	size_t const n)
{
	gl_job *const j = &g_gl_job;
	bool const screen = kind == BUST_SHADER_SCREEN;
	bool const mine = j->running && j->kind == kind && j->def == g_current[kind] && j->scan == g_scan;
	if (g_blocking || !g_gl_worker_set || !bust_gl_binaries(gl)) {
		gl_job_end(j);   /* nothing is linked here while the worker links */
		return be_set(gl, NULL, screen, d, fx, err, n) ? SET_OK : SET_FAILED;
	}
	if (j->running && !mine) {   /* another choice's: let it end */
		if (!atomic_load(&j->done)) {
			return SET_PENDING;
		}
		gl_job_end(j);
	}
	if (!j->running) {
		if (!gl_job_begin(j, gl, kind, d, fx)) {
			return be_set(gl, NULL, screen, d, fx, err, n) ? SET_OK : SET_FAILED;   /* no context or no thread: linked here */
		}
		return SET_PENDING;
	}
	if (!atomic_load(&j->done)) {
		return SET_PENDING;
	}
	pthread_join(j->thread, NULL);
	/* the programs from their binaries; one the worker did not link (an effect that does not build: its error comes from
	 * here) is linked from its text */
	f64 const t0 = now_ms();
	int loaded = 0, linked = 0;
	bust_gl_use_binaries(gl, true);
	bool const ok = be_set(gl, NULL, screen, d, fx, err, n);
	if (ok && (j->base & BUST_GL_BASE_HULL)) {
		bust_gl_hull_prepare(gl);
	}
	bust_gl_binaries_used(gl, &loaded, &linked);
	bust_gl_use_binaries(gl, false);
	bust_infof("shaders: %s: its programs linked on a thread in %.0f ms; set in %.1f ms, %d from their binaries and %d linked here\n", d->id, j->ms,
		now_ms() - t0, loaded, linked);
	gl_job_free(j);
	return ok ? SET_OK : SET_FAILED;
}

bool bust_shaders_busy(void) { return g_wait; }
void bust_shaders_set_blocking(bool const on) { g_blocking = on; }

void bust_shaders_shutdown(void)
{
#ifdef BUST_VULKAN
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		job_end(&g_job[kind]);
	}
#endif
	gl_job_end(&g_gl_job);
	g_wait = false;
}

/* A kind's chosen effect as the OpenGL back end takes it, with its parameters' values: the definition, NULL none. */
static bust_shader_def const *fill_fx(int const kind, bust_gl_effect *const fx)
{
	memset(fx, 0, sizeof *fx);
	bust_shader_def const *const d = g_current[kind] >= 0 ? &g_def[g_current[kind]] : NULL;
	if (d) {
		fx->shade = d->shade;
		fx->post = d->post;
		fx->screen = d->screen;
		fx->vertex = d->vertex;
		fx->outline = d->outline.code;
		fx->params = d->params;
		fx->buffers = d->buffers;
		for (int k = 0; k < d->buffers; k++) {
			fx->buf_id[k] = d->buf[k].id; fx->buf_code[k] = d->buf[k].code; fx->buf_scale[k] = d->buf[k].scale;
			fx->buf_when[k] = d->buf[k].when + 1;
		}
		for (int k = 0; k < d->params; k++) {
			fx->param_name[k] = d->param[k].id; fx->param[k] = d->param[k].value[g_param[kind][k]];
		}
	}
	return d;
}

void bust_shaders_forget_backend(void)
{
	gl_job_end(&g_gl_job);   /* the windows and their contexts may be made again: no worker's left at it */
	g_applied_gl = NULL; g_state_gl = NULL; g_state_vk = NULL;
}

bool bust_shaders_runs(int i) { return i >= 0 && i < g_count && g_available; }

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
	if (g_es2 || g_ps1) {
		be = NULL;
	}
	g_available = be != NULL;
	/* an OpenGL worker's programs nobody waits for any more (the effect was taken off, or the back end is another) */
	if (g_gl_job.running && atomic_load(&g_gl_job.done)
		&& (!gl || !be || g_current[g_gl_job.kind] != g_gl_job.def || g_gl_job.scan != g_scan)) {
		gl_job_end(&g_gl_job);
	}
	if (!be) {
		g_applied_gl = NULL; g_state_gl = NULL; g_state_vk = NULL; return;
	}
	if (be != g_applied_gl || g_gen != g_applied_gen || g_wait) {
		bool const same_gl = be == g_applied_gl;
		g_applied_gl = be;
		g_applied_gen = g_gen;
		g_wait = false;
		for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
			bool const screen = kind == BUST_SHADER_SCREEN;
			bust_gl_effect fx;
			bust_shader_def const *const d = fill_fx(kind, &fx);
			bool const runs = d && bust_shaders_runs(g_current[kind]);
			/* a parameter's change alone: the uniforms, no compile (the effect stays the one compiled for this choice) */
			if (same_gl && runs && be_on(gl, vk, screen) && g_compiled[kind] == g_current[kind]) {
				be_params(gl, vk, screen, fx.param, fx.params);
				continue;
			}
			/* nothing chosen and nothing on: nothing to take off (a pass that only waits for the other kind's builds) */
			if (same_gl && !runs && !be_on(gl, vk, screen) && g_compiled[kind] == -1) {
				continue;
			}
			char err[600] = "";
			int set = SET_FAILED;
			bool const threaded = runs;   /* an effect's builds on a thread; taking one off, here */
#ifdef BUST_VULKAN
			if (threaded && vk) {
				set = vk_set_built(vk, kind, d, &fx, err, sizeof err);
			}
#endif
			if (threaded && gl) {
				set = gl_set_built(gl, kind, d, &fx, err, sizeof err);
			}
			if (!threaded) {
				set = be_set(gl, vk, screen, runs ? d : NULL, runs ? &fx : NULL, err, sizeof err) ? SET_OK : SET_FAILED;
			}
			if (set == SET_PENDING) {
				g_wait = true;
				continue;
			}
			if (set == SET_FAILED) {
				bust_errorf("shaders: %s: %s\n", g_def[g_current[kind]].id, err);
				g_current[kind] = -1;
				reset_params(kind);
				g_compiled[kind] = -1;
			} else {
				g_compiled[kind] = runs ? g_current[kind] : -1;
				if (runs) {
					printf("shaders: %s on (%s shader)\n", d->id, screen ? "screen" : "scene");
				}
			}
		}
		g_blocking = false;
	}
	g_state_gl = gl;
	g_state_vk = vk;
	bust_shaders_set_state(g_state);
	if (gl) {
		bust_gl_set_time(gl, (f32)seconds);
	}
#ifdef BUST_VULKAN
	if (vk) {
		bust_vk_set_time(vk, (f32)seconds);
	}
#endif
}

bool bust_shaders_outline(f32 *const width, f32 *const rgb, bool *const marks)
{
	memset(width, 0, BUST_SHADER_PARTS * sizeof *width);
	rgb[0] = rgb[1] = rgb[2] = 0.0f;
	*marks = false;
	int const i = g_current[BUST_SHADER_SCENE];
	if (i < 0 || !g_applied_gl || g_compiled[BUST_SHADER_SCENE] != i) {
		return false;
	}
	bust_shader_def const *const d = &g_def[i];
	*marks = d->shade != NULL;
	if (!d->outline.on) {
		return false;
	}
	for (int p = 0; p < BUST_SHADER_PARTS; p++) {
		int const k = d->outline.param[p];
		width[p] = k >= 0 ? d->param[k].value[g_param[BUST_SHADER_SCENE][k]] : d->outline.width[p];
	}
	memcpy(rgb, d->outline.rgb, sizeof d->outline.rgb);
	return true;
}

void bust_shaders_set_state(f32 const *const st)
{
	if (st != g_state) {
		memcpy(g_state, st, sizeof g_state);
	}
	bust_gl_set_fx_state(g_state_gl, g_state);
#ifdef BUST_VULKAN
	bust_vk_set_fx_state(g_state_vk, g_state);
#endif
}

bool bust_shaders_available(void) { return g_available; }
bool bust_shaders_testable(void) { return g_available && (g_current[0] >= 0 || g_current[1] >= 0); }

/* ── The chosen effects on a back end of a measurement's own (main.c, the SHADERS page's BENCHMARK) ─────────────────────────────────────────────────────────────────────────────────── */

bool bust_shaders_apply_to(bust_gl *const gl, struct bust_vk *const vk, char *const err, size_t const n)
{
	for (int kind = 0; kind < BUST_SHADER_KINDS; kind++) {
		bust_gl_effect fx;
		bust_shader_def const *const d = fill_fx(kind, &fx);
		if (!d) {
			continue;
		}
		if (!be_set(gl, vk, kind == BUST_SHADER_SCREEN, d, &fx, err, n)) {
			return false;
		}
	}
	return true;
}

int bust_shaders_reload(bust_shader_build_fn const fn, void *const user)
{
	char line[1400];
	bust_shaders_shutdown();   /* builds of the old text being made are of no use */
	int const n = bust_shaders_scan();
	g_compiled[0] = g_compiled[1] = -2;   /* compiled anew at the next sync, even the same choice */
	g_gen++;
	snprintf(line, sizeof line, "%d effects read again%s", n, g_current[0] >= 0 || g_current[1] >= 0 ? "; the chosen ones compile at the next frame" : "");
	if (fn) {
		fn(user, true, line);
	}
	return n;
}

void bust_shaders_list(bust_shader_build_fn const fn, void *const user)
{
	char line[400];
	for (int i = 0; fn && i < g_count; i++) {
		bust_shader_def const *const d = &g_def[i];
		bust_shader_kind const kind = bust_shader_kind_of(d);
		snprintf(line, sizeof line, "%s%.23s: %s shader, %s%s", g_current[kind] == i ? "* " : "  ", d->id, kind == BUST_SHADER_SCREEN ? "screen" : "scene",
			d->root < 0 ? "the engine's" : "a mod's", g_available ? "" : " (off here)");
		fn(user, true, line);
	}
}

u32 bust_shaders_fold(u32 h)
{
	bool const back[3] = { g_available, g_es2, g_ps1 };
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
		snprintf(rows[n].label, sizeof rows[n].label, "%s",
			g_ps1 ? "NOT UNDER THE PS1 GRAPHICS TYPES" : g_es2 ? "NEEDS OPENGL ES 3.0, GL 3.3 OR VULKAN" : "NEEDS THE OPENGL OR VULKAN RENDERER");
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
			/* none under the PS1 types, whose rows a pick would change */
			r->enabled = i < 0 || !g_ps1;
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
