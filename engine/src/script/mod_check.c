/* mod_check.c — see mod_check.h. */
#include "mod_check.h"

#if BUST_MACHINE_MOD_TOOLS

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>

#include "lauxlib.h"
#include "lua.h"

#include "../app/paths.h"
#include "../model/dancer_gltf.h"
#include "../pack/zip.h"
#include "api.h"
#include "bdat.h"
#include "script.h"

enum {
	FILES_MAX = 2048,
	PATH_LEN = 300,
};

typedef struct {
	char const *dir, *engine;
	bust_mod_report *rep;
	bust_mod_say say;
	void *user;
	char file[FILES_MAX][PATH_LEN];   /* every file, relative to the mod */
	bool used[FILES_MAX];             /* at a path the engine reads, or named by one of the mod's files */
	int count;
} check;

BUST_PRINTF(3, 4)
static void note(check *const c, int const level, char const *const fmt, ...)
{
	char line[400];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (level == BUST_LOG_ERROR) {
		c->rep->errors++;
	}
	if (level == BUST_LOG_WARNING) {
		c->rep->warnings++;
	}
	if (c->say) {
		c->say(c->user, level, line);
	}
}

static bool is_dir(char const *const path) { struct stat st; return stat(path, &st) == 0 && S_ISDIR(st.st_mode); }
static bool is_file(char const *const path) { struct stat st; return stat(path, &st) == 0 && !S_ISDIR(st.st_mode); }

static void walk(check *const c, char const *const rel)
{
	char path[1400];
	snprintf(path, sizeof path, "%.1000s%s%.300s", c->dir, rel[0] ? "/" : "", rel);
	DIR *const d = opendir(path);
	if (!d) {
		return;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char sub[PATH_LEN], full[1800];
		if (snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name) >= (int)sizeof sub) {
			note(c, BUST_LOG_WARNING, "%s/%s: the path is too long, not read", rel, e->d_name); continue;
		}
		snprintf(full, sizeof full, "%.1000s/%s", c->dir, sub);
		if (is_dir(full)) {
			walk(c, sub);
		} else if (c->count < FILES_MAX) {
			snprintf(c->file[c->count++], PATH_LEN, "%s", sub);
		}
	}
	closedir(d);
}

static bool starts(char const *s, char const *const prefix) { return !strncmp(s, prefix, strlen(prefix)); }
static bool ends(char const *s, char const *const suffix) { size_t const n = strlen(s), m = strlen(suffix); return n >= m && !strcmp(s + n - m, suffix); }

/* `rel` (from the mod's top) is one of the mod's files: marked used. */
static bool have(check *const c, char const *const rel)
{
	for (int i = 0; i < c->count; i++) {
		if (!strcmp(c->file[i], rel)) {
			c->used[i] = true; return true;
		}
	}
	return false;
}

/* a/b/../c and ./ parts folded, as a path named from a file inside the mod */
static void fold(char const *const base_dir, char const *const named, char *const out, size_t n)
{
	char buf[2 * PATH_LEN], *part[64];
	int parts = 0;
	snprintf(buf, sizeof buf, "%s%s%s", base_dir, base_dir[0] ? "/" : "", named);
	char *save = NULL;
	for (char *p = bust_strtok(buf, "/", &save); p; p = bust_strtok(NULL, "/", &save)) {
		if (!strcmp(p, ".")) {
			continue;
		}
		if (!strcmp(p, "..")) {
			if (parts) {
				parts--;
			}
			continue;
		}
		if (parts < 64) {
			part[parts++] = p;
		}
	}
	out[0] = 0;
	for (int i = 0; i < parts; i++) {
		strncat(out, part[i], n - strlen(out) - 1);
		if (i + 1 < parts) {
			strncat(out, "/", n - strlen(out) - 1);
		}
	}
}

/* A file one of the mod's files names, relative to `base_dir`: there, or an error (a warning when `optional`). */
static bool named(check *const c, char const *const who, char const *const what, char const *const base_dir, char const *const path, bool const optional)
{
	if (!path || !path[0]) {
		return false;
	}
	if (path[0] == '/') {
		note(c, BUST_LOG_WARNING, "%s: %s is an absolute path (%s): the mod will not work elsewhere", who, what, path); return is_file(path);
	}
	char rel[PATH_LEN];
	fold(base_dir, path, rel, sizeof rel);
	if (have(c, rel)) {
		return true;
	}
	note(c, optional ? BUST_LOG_WARNING : BUST_LOG_ERROR, "%s: %s %s is missing (looked for %s)", who, what, path, rel);
	return false;
}

/* A Lua module a mod's file names (stages.rail.show): the mod's own, else the engine's. */
static void module_named(check *const c, char const *const who, char const *const module)
{
	char rel[PATH_LEN], path[1400];
	snprintf(rel, sizeof rel, "%s.lua", module);
	for (char *p = rel; *p && p < rel + strlen(rel) - 4; p++) {
		if (*p == '.') {
			*p = '/';
		}
	}
	if (have(c, rel)) {
		return;
	}
	if (c->engine) {
		snprintf(path, sizeof path, "%.1000s/%s", c->engine, rel);
		if (is_file(path)) {
			return;
		}
	}
	note(c, BUST_LOG_ERROR, "%s: the script %s is missing (%s in the mod, or the engine's)", who, module, rel);
}

static void lower(char *s)
{
	for (; *s; s++) {
		if (*s >= 'A' && *s <= 'Z') {
			*s += 'a' - 'A';
		}
	}
}

static bdat *load(check *const c, char const *const rel)
{
	char path[1400], err[300] = "";
	snprintf(path, sizeof path, "%.1000s/%s", c->dir, rel);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f) {
		note(c, BUST_LOG_ERROR, "%s", err[0] ? err : rel);
	}
	return f;
}

BUST_PRINTF(4, 5)
static void check_tell(bust_mod_say const say, void *const user, int const level, char const *const fmt, ...)
{
	char line[600];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (say) {
		say(user, level, line);
	}
}

bool bust_model_check(char const *const glb, char const (*clips)[2][32], int const clip_rows, bust_mod_say const say, void *const user, int *const filled)
{
	blob b;
	if (filled) {
		*filled = 0;
	}
	if (!blob_read_file(&b, glb)) {
		check_tell(say, user, BUST_LOG_ERROR, "%s: cannot be read", glb); return false;
	}
	static bust_gltf g;
	char err[300] = "";
	if (!bust_gltf_read(&g, b.data, b.size, err, sizeof err)) {
		check_tell(say, user, BUST_LOG_ERROR, "%s: %s", glb, err); blob_free(&b); return false;
	}
	static bust_mesh mesh;
	static bust_anim anim;
	static bust_dancer_gltf_opts o;
	memset(&mesh, 0, sizeof mesh); memset(&anim, 0, sizeof anim); memset(&o, 0, sizeof o);
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		o.slot_anim[s] = -1;
	}
	/* 0 a stand-in, 1 an animation by its name, 2 by the dancer file's [clips] */
	u8 how[BUST_DANCER_CLIP_SLOTS] = { 0 };
	for (int i = 0; i < g.animation_count; i++) {
		int const s = bust_dancer_clip_slot(g.animation[i].name);
		if (s >= 0 && s < BUST_DANCER_CLIP_SLOTS) {
			how[s] = 1;
		}
	}
	bool ok = true;
	for (int r = 0; r < clip_rows; r++) {
		char *e;
		long const v = strtol(clips[r][0], &e, 0);
		int const s = *e || e == clips[r][0] ? bust_dancer_clip_slot(clips[r][0]) : (int)v;
		int a = -1;
		for (int i = 0; i < g.animation_count; i++) {
			if (!strcmp(g.animation[i].name, clips[r][1])) {
				a = i;
			}
		}
		if (s < 0 || s >= BUST_DANCER_CLIP_SLOTS) {
			check_tell(say, user, BUST_LOG_ERROR, "[clips] %s: not a clip slot (0 .. 83 or a label)", clips[r][0]); ok = false; continue;
		}
		if (a < 0) {
			check_tell(say, user, BUST_LOG_ERROR, "[clips] %s: the model has no animation named %s", clips[r][0], clips[r][1]); ok = false; continue;
		}
		o.slot_anim[s] = a;
		how[s] = 2;
	}
	bust_dancer_gltf_slots(&g, o.slot_anim);
	if (!bust_dancer_from_gltf(&mesh, &anim, &g, &o, err, sizeof err)) {
		check_tell(say, user, BUST_LOG_ERROR, "%s: %s", glb, err);
		bust_gltf_free(&g); blob_free(&b);
		return false;
	}
	check_tell(say, user, BUST_LOG_INFO, "%s: %d joints, %d triangles, %d skins, %d animations", glb, mesh.node_count, mesh.native_face_count, g.skin_count, g.animation_count);
	int own = 0, unplaced = 0;
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		own += how[s] != 0;
	}
	/* the animations no slot plays */
	for (int i = 0; i < g.animation_count; i++) {
		bool played = false;
		for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
			if (o.slot_anim[s] == i && how[s]) {
				played = true;
			}
		}
		if (!played) {
			unplaced++; check_tell(say, user, BUST_LOG_WARNING, "animation %s: no slot plays it by its name (name it after a slot, or give it a [clips] row)", g.animation[i].name);
		}
	}
	/* the slots, each with what it plays */
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		int const a = o.slot_anim[s];
		char const *const label = bust_dancer_clip_label(s);
		check_tell(say, user, BUST_LOG_INFO, "  slot %2d %-10s %s %s", s, label ? label : "", how[s] == 1 ? "its own:" : how[s] == 2 ? "[clips]: " : "stand-in:",
			a >= 0 && a < g.animation_count ? g.animation[a].name : "(none)");
	}
	int const wait = bust_dancer_clip_slot("WAIT");
	if (!g.animation_count) {
		check_tell(say, user, BUST_LOG_WARNING, "%s: no animations: the dancer stands in its rest pose", glb);
	} else if (wait >= 0 && !how[wait]) {
		check_tell(say, user, BUST_LOG_WARNING, "%s: no idle (WAIT): the first animation stands in for every slot without its own", glb);
	}
	check_tell(say, user, own == BUST_DANCER_CLIP_SLOTS ? BUST_LOG_INFO : BUST_LOG_WARNING, "%s: %d of %d clip slots have an animation of their own, %d play a stand-in; %d animations unused",
		glb, own, BUST_DANCER_CLIP_SLOTS, BUST_DANCER_CLIP_SLOTS - own, unplaced);
	if (filled) {
		*filled = own;
	}
	bust_mesh_free(&mesh);
	bust_anim_free(&anim);
	bust_gltf_free(&g);
	blob_free(&b);
	return ok;
}

/* the model check's lines, counted into the mod's report */
static void model_say(void *const user, int const level, char const *const line)
{
	check *const c = (check *)user;
	if (level == BUST_LOG_INFO && starts(line, "  slot")) {
		return;   /* the slot table is the model tool's */
	}
	note(c, level, "%s", line);
}

/* data/dancers/<code>.bdat: its model files; `own` (a dancer with no base) needs a model and should name a stage */
static void check_dancer(check *const c, char const *const rel, bool const own)
{
	bdat *f = load(c, rel);
	if (!f) {
		return;
	}
	int const sec = bdat_section(f, "dancer");
	char v[PATH_LEN] = "";
	bool model = sec >= 0 && bdat_text(f, sec, "model", v, sizeof v);
	if (model && named(c, rel, "the model", "data/dancers", v, false) && v[0] != '/') {
		static char rows[BUST_DANCER_CLIP_SLOTS][2][32];
		int n = 0;
		int const cs = bdat_section(f, "clips");
		int const nrows = cs >= 0 ? bdat_rows(f, cs) : 0;
		for (int r = 0; r < nrows; r++) {
			if (n >= BUST_DANCER_CLIP_SLOTS) {
				break;
			}
			if (bdat_row_text(f, cs, r, 0, rows[n][0], 32) && bdat_row_text(f, cs, r, 1, rows[n][1], 32)) {
				n++;
			}
		}
		char mrel[PATH_LEN], path[1400];
		fold("data/dancers", v, mrel, sizeof mrel);
		snprintf(path, sizeof path, "%.1000s/%.299s", c->dir, mrel);
		bust_model_check(path, (char const (*)[2][32])rows, n, model_say, c, NULL);
	}
	if (sec >= 0 && bdat_text(f, sec, "model_b", v, sizeof v)) {
		named(c, rel, "costume B's model", "data/dancers", v, false);
	}
	int const snd = bdat_section(f, "sounds");
	for (int r = 0; snd >= 0 && r < bdat_rows(f, snd); r++) {
		if (bdat_row_text(f, snd, r, 1, v, sizeof v)) {
			named(c, rel, "the sound", "data/dancers", v, true);
		}
	}
	if (own && !model) {
		note(c, BUST_LOG_ERROR, "%s: a dancer of its own (base -) needs a model", rel);
	}
	if (own && !(sec >= 0 && bdat_has(f, sec, "stage"))) {
		note(c, BUST_LOG_WARNING, "%s: no stage: the dancer dances on the debug stage", rel);
	}
	bdat_free(f);
}

static void check_roster(check *const c)
{
	if (!have(c, "data/roster.bdat")) {
		return;
	}
	bdat *const f = load(c, "data/roster.bdat");
	if (!f) {
		return;
	}
	int const sec = bdat_section(f, "dancers");
	int const nrows = sec >= 0 ? bdat_rows(f, sec) : 0;
	for (int r = 0; r < nrows; r++) {
		char code[16] = "", base[16] = "", rel[PATH_LEN];
		if (!bdat_row_text(f, sec, r, 0, code, sizeof code) || !bdat_row_text(f, sec, r, 1, base, sizeof base)) {
			continue;
		}
		c->rep->dancers++;
		bool const own = !strcmp(base, "-");
		lower(code);
		snprintf(rel, sizeof rel, "data/dancers/%s.bdat", code);
		if (have(c, rel)) {
			check_dancer(c, rel, own);
		} else if (own) {
			note(c, BUST_LOG_ERROR, "data/roster.bdat: %s has no base and no %s", code, rel);
		} else {
			note(c, BUST_LOG_INFO, "data/roster.bdat: %s is %s under another code (no %s)", code, base, rel);
		}
	}
	bdat_free(f);
}

static char const *field(lua_State *const L, int const t, char const *const key)
{
	lua_getfield(L, t, key);
	char const *s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
	lua_pop(L, 1);   /* the string stays in its table */
	return s;
}

/* custom_stages.lua: run in a state of its own (the mod's modules, then the engine's), each definition's files followed */
static void check_stages(check *const c)
{
	if (!have(c, "custom_stages.lua")) {
		return;
	}
	char const *const roots[2] = { c->dir, c->engine };
	bust_script *const sc = bust_script_create(roots, c->engine ? 2 : 1);
	if (!sc) {
		return;
	}
	lua_State *const L = bust_script_state(sc);
	char path[1400];
	snprintf(path, sizeof path, "%.1000s/custom_stages.lua", c->dir);
	if (luaL_loadfilex(L, path, "t") != LUA_OK || lua_pcall(L, 0, 1, 0) != LUA_OK) {
		note(c, BUST_LOG_ERROR, "custom_stages.lua: %s", lua_tostring(L, -1));
		bust_script_destroy(sc);
		return;
	}
	if (!lua_istable(L, -1)) {
		note(c, BUST_LOG_ERROR, "custom_stages.lua: it returns no table of definitions"); bust_script_destroy(sc); return;
	}
	int const defs = lua_gettop(L);
	lua_pushnil(L);
	while (lua_next(L, defs)) {
		int const t = lua_gettop(L);
		if (lua_type(L, -2) != LUA_TSTRING || !lua_istable(L, t)) {
			lua_pop(L, 1); continue;
		}
		char who[64];
		snprintf(who, sizeof who, "stage %.40s", lua_tostring(L, -2));
		c->rep->stages++;
		bool const own = !field(L, t, "base");
		char const *const data = field(L, t, "data"), *const mesh = field(L, t, "mesh"), *const music = field(L, t, "music");
		lua_getfield(L, t, "geometry");
		bool const geometry = lua_isfunction(L, -1);
		lua_pop(L, 1);
		if (data && named(c, who, "the data", "", data, false)) {
			char rel[PATH_LEN];
			fold("", data, rel, sizeof rel);
			bdat *const f = load(c, rel);
			if (f && own && bdat_section(f, "chart") < 0) {
				note(c, BUST_LOG_ERROR, "%s: %s has no [chart]: there is no round without one", who, data);
			}
			if (f && own && bdat_section(f, "lights") < 0) {
				note(c, BUST_LOG_WARNING, "%s: %s has no [lights]", who, data);
			}
			if (f) {
				bdat_free(f);
			}
		} else if (own && !data) {
			note(c, BUST_LOG_ERROR, "%s: a stage of its own needs `data` (a .bdat with its [chart])", who);
		}
		if (mesh) {
			named(c, who, "the mesh", "", mesh, false);
		} else if (own && !geometry) {
			note(c, BUST_LOG_ERROR, "%s: a stage of its own needs a `mesh` or a `geometry` function", who);
		}
		if (music && music[0] != '@') {
			named(c, who, "the music", "", music, true);
		} else if (own && !music) {
			note(c, BUST_LOG_WARNING, "%s: no music: the round plays silent (\"@chart\" is the engine's own)", who);
		}
		named(c, who, "the select picture", "", field(L, t, "select_image"), true);
		lua_getfield(L, t, "camera");
		if (own && !lua_istable(L, -1)) {
			note(c, BUST_LOG_WARNING, "%s: no camera path: without the disc's director only a behaviour's camera hook moves the camera", who);
		}
		lua_pop(L, 1);
		lua_getfield(L, t, "images");
		for (lua_Integer k = 1; lua_istable(L, -1) && k <= luaL_len(L, -1); k++) {
			if (lua_rawgeti(L, -1, k) == LUA_TSTRING) {
				named(c, who, "the image", "", lua_tostring(L, -1), false);
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		lua_getfield(L, t, "sounds");
		for (lua_Integer k = 1; lua_istable(L, -1) && k <= luaL_len(L, -1); k++) {
			if (lua_rawgeti(L, -1, k) == LUA_TTABLE) {
				named(c, who, "the sound", "", field(L, lua_gettop(L), "file"), true);
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		lua_getfield(L, t, "behaviours");
		for (lua_Integer k = 1; lua_istable(L, -1) && k <= luaL_len(L, -1); k++) {
			if (lua_rawgeti(L, -1, k) == LUA_TTABLE) {
				char const *m = field(L, lua_gettop(L), "script");
				if (m) {
					module_named(c, who, m);
				} else {
					note(c, BUST_LOG_ERROR, "%s: behaviour %d names no script", who, (int)k);
				}
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		lua_settop(L, t - 1);   /* the key stays for the next */
	}
	bust_script_destroy(sc);
}

/* a file's kind by its path: counted, parsed where that can be done alone, marked used when the engine reads that path */
static void classify(check *const c, int i)
{
	char const *const f = c->file[i];
	if (!strcmp(f, "mod.bdat") || !strcmp(f, "custom_stages.lua") || !strcmp(f, "completion.lua")) {
		c->used[i] = true;
	} else if (starts(f, "data/") && ends(f, ".bdat")) {
		c->used[i] = true;
		c->rep->data++;
		if (starts(f, "data/dancers/") && !strstr(f + 13, "/")) {
			c->rep->dancers += !have(c, "data/roster.bdat");
		}
		char path[1400], err[300] = "";
		snprintf(path, sizeof path, "%.1000s/%s", c->dir, f);
		bdat *const b = bdat_load(path, err, sizeof err);
		if (!b) {
			note(c, BUST_LOG_ERROR, "%s", err[0] ? err : f);
		} else {
			if (starts(f, "data/stages/")) {   /* a stage layer's behaviours */
				for (int s = bdat_section(b, "behaviour"); s >= 0; s = bdat_section_next(b, s, "behaviour")) {
					char m[128];
					if (bdat_text(b, s, "script", m, sizeof m)) {
						module_named(c, f, m);
					}
				}
			}
			if (starts(f, "data/dancers/") && !have(c, "data/roster.bdat")) {
				check_dancer(c, f, false);
			}
			bdat_free(b);
		}
	} else if ((starts(f, "stages/") || starts(f, "effects/") || starts(f, "styles/") || starts(f, "auto/") || starts(f, "mods/")) && ends(f, ".lua")) {
		c->used[i] = true;
		c->rep->scripts++;
	} else if (starts(f, "textures/") && ends(f, ".png")) {
		c->used[i] = true; c->rep->textures++;
	} else if (starts(f, "assets/") || starts(f, "lang/")) {
		c->used[i] = true;
	} else if (starts(f, "shaders/")) {
		c->used[i] = true;   /* shader effects and the GLSL files they name */
	}
}

/* A Lua file's uses of the engine's API (`bust.TABLE.NAME`, comments left out) that script/api_list.h lacks: a typo, a
 * function of another version or of the old flat tables, which would fail only when the line runs. */
static void check_api_names(check *const c, char const *const rel, char const *const text, size_t const n)
{
	int told = 0;
	size_t i = 0;
	while (i + 5 < n && told < 8) {
		if (text[i] == '-' && text[i + 1] == '-') {
			while (i < n && text[i] != '\n') {
				i++;
			}
			i++;
			continue;
		}
		if (strncmp(text + i, "bust.", 5) || (i && (isalnum((unsigned char)text[i - 1]) || text[i - 1] == '_' || text[i - 1] == '.'))) {
			i++;
			continue;
		}
		size_t k = i + 5;
		char part[2][48];
		int parts = 0;
		while (parts < 2) {
			size_t m = 0;
			while (k < n && m + 1 < sizeof part[0] && (isalnum((unsigned char)text[k]) || text[k] == '_')) {
				part[parts][m++] = text[k++];
			}
			part[parts][m] = 0;
			if (!m) {
				break;
			}
			parts++;
			if (k >= n || text[k] != '.') {
				break;
			}
			k++;
		}
		if (!parts) {
			i++;
			continue;
		}
		char table[64];
		snprintf(table, sizeof table, "bust.%s", part[0]);
		if (!strcmp(part[0], "gate")) {
			i = k + 1; continue;
		}   /* the gate bits' table */
		if (parts == 1) {   /* the table itself (an alias), else a name straight on bust (not a table) */
			if (!bust_api_table(table)) {
				note(c, BUST_LOG_WARNING, "%s: %s is not in the engine's API (--dump-api lists it)", rel, table); told++;
			}
		} else if (!bust_api_has(table, part[1])) {
			note(c, BUST_LOG_WARNING, "%s: %s.%s is not in the engine's API (--dump-api lists it)", rel, table, part[1]);
			told++;
		}
		i = k + 1;
	}
}

/* every Lua file compiles, and calls only the API's functions */
static void check_lua(check *const c)
{
	lua_State *const L = luaL_newstate();
	if (!L) {
		return;
	}
	for (int i = 0; i < c->count; i++) {
		if (!ends(c->file[i], ".lua")) {
			continue;
		}
		char path[1400];
		snprintf(path, sizeof path, "%.1000s/%.299s", c->dir, c->file[i]);
		if (luaL_loadfilex(L, path, "t") != LUA_OK) {
			note(c, BUST_LOG_ERROR, "%s", lua_tostring(L, -1));
		}
		lua_settop(L, 0);
		enum { TEXT_MAX = 1 << 20 };   /* of a script, read for its names */
		FILE *const f = fopen(path, "rb");
		char *const text = f ? bust_alloc(TEXT_MAX) : NULL;
		if (text) {
			size_t const n = fread(text, 1, TEXT_MAX, f);
			check_api_names(c, c->file[i], text, n);
		}
		bust_free(text);
		if (f) {
			fclose(f);
		}
	}
	lua_close(L);
}

/* The check of `c`'s mod (its directory, the report and the listener set). */
static bool check_mod(check *const c, bust_mod_report *const out)
{
	char const *const dir = c->dir;
	char path[1400], err[300] = "";
	snprintf(path, sizeof path, "%.1000s/mod.bdat", dir);
	bdat *const m = bdat_load(path, err, sizeof err);
	if (!m) {
		note(c, BUST_LOG_ERROR, "%s", err[0] ? err : "no mod.bdat: not a mod"); return false;
	}
	int const sec = bdat_section(m, "mod");
	if (sec < 0 || !bdat_text(m, sec, "name", out->name, sizeof out->name)) {
		note(c, BUST_LOG_WARNING, "mod.bdat: no [mod] name: the directory's name is used");
	}
	char v[160];
	if (sec < 0 || !bdat_text(m, sec, "author", v, sizeof v)) {
		note(c, BUST_LOG_WARNING, "mod.bdat: no author");
	}
	if (sec < 0 || !bdat_text(m, sec, "license", v, sizeof v)) {
		note(c, BUST_LOG_WARNING, "mod.bdat: no license: say under which terms the mod is shared");
	}
	int const credits = bdat_section(m, "credits");
	if (credits < 0 || !bdat_rows(m, credits)) {
		note(c, BUST_LOG_WARNING, "mod.bdat: no [credits: what who license] rows: name the author of each work in the mod");
	}
	bdat_free(m);

	walk(c, "");
	out->files = c->count;
	if (c->count == FILES_MAX) {
		note(c, BUST_LOG_WARNING, "more than %d files: the rest are not checked", FILES_MAX);
	}
	for (int i = 0; i < c->count; i++) {
		classify(c, i);
	}
	check_roster(c);
	check_stages(c);
	check_lua(c);
	for (int i = 0; i < c->count; i++) {
		if (!c->used[i]) {
			out->other++;
			note(c, BUST_LOG_INFO, "%s: at no path the engine reads and named by none of the mod's files (carried, not used)", c->file[i]);
		}
	}
	note(c, BUST_LOG_INFO, "%s: %d files: %d stages, %d dancers, %d data files, %d scripts, %d textures, %d unused; %d errors, %d warnings",
		out->name[0] ? out->name : "(unnamed)", out->files, out->stages, out->dancers, out->data, out->scripts, out->textures, out->other, out->errors, out->warnings);
	return true;
}

bool bust_mod_check(char const *const dir, char const *const engine_scripts, bust_mod_report *const out, bust_mod_say const say, void *const user)
{
	memset(out, 0, sizeof *out);
	check *const c = bust_calloc(1, sizeof *c);   /* large (the mod's files' list): the check's alone */
	if (!c) {
		return false;
	}
	c->dir = dir; c->engine = engine_scripts; c->rep = out; c->say = say; c->user = user;
	bool const ok = check_mod(c, out);
	bust_free(c);
	return ok;
}

/* ── packing and installing ───────────────────────────────────────────────── */

typedef struct { bust_zip_writer *z; char const *dir; int files; bool failed; } packer;

static void pack_walk(packer *p, char const *const rel)
{
	char path[1400];
	snprintf(path, sizeof path, "%.1000s%s%.300s", p->dir, rel[0] ? "/" : "", rel);
	DIR *const d = opendir(path);
	if (!d) {
		return;
	}
	while (!p->failed) {
		struct dirent const *const e = readdir(d);
		if (!e) {
			break;
		}
		if (e->d_name[0] == '.') {
			continue;
		}
		char sub[PATH_LEN], full[1800];
		if (snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name) >= (int)sizeof sub) {
			continue;
		}
		snprintf(full, sizeof full, "%.1000s/%s", p->dir, sub);
		if (is_dir(full)) {
			pack_walk(p, sub); continue;
		}
		blob b;
		if (!blob_read_file(&b, full) || !bust_zip_add(p->z, sub, b.data, b.size)) {
			p->failed = true;
		} else {
			p->files++; blob_free(&b);
		}
	}
	closedir(d);
}

int bust_mod_pack(char const *const dir, char const *const zip, char *err, size_t err_size)
{
	char path[1400];
	snprintf(path, sizeof path, "%.1000s/mod.bdat", dir);
	if (!is_file(path)) {
		snprintf(err, err_size, "%s: no mod.bdat: not a mod", dir); return -1;
	}
	packer p = { bust_zip_create(zip), dir, 0, false };
	if (!p.z) {
		snprintf(err, err_size, "%s: cannot be written", zip); return -1;
	}
	pack_walk(&p, "");
	if (!bust_zip_finish(p.z) || p.failed) {
		remove(zip); snprintf(err, err_size, "%s: writing failed", zip); return -1;
	}
	return p.files;
}

static bool saw_mod(void *const user, char const *const name, u8 const *const data, size_t n)
{
	(void)data; (void)n;
	if (!strcmp(name, "mod.bdat")) {
		*(bool *)user = true;
	}
	return true;
}

bool bust_mod_install(char const *const path, char const *const mods_dir, char *const name, size_t const name_size, char *err, size_t err_size)
{
	char clean[1024], out[1400];
	snprintf(clean, sizeof clean, "%s", path);
	size_t n = strlen(clean);
	while (n > 1 && (clean[n - 1] == '/' || clean[n - 1] == '\\')) {
		clean[--n] = 0;
	}
	char const *base = strrchr(clean, '/');
#ifdef _WIN32
	char const *const bs = strrchr(clean, '\\');
	if (bs && (!base || bs > base)) {
		base = bs;
	}
#endif
	base = base ? base + 1 : clean;
	if (!bust_make_dirs(mods_dir)) {
		snprintf(err, err_size, "%s: cannot be made", mods_dir); return false;
	}
	if (is_dir(clean)) {
		snprintf(name, name_size, "%.100s.zip", base);
		snprintf(out, sizeof out, "%.1000s/%s", mods_dir, name);
		return bust_mod_pack(clean, out, err, err_size) >= 0;
	}
	if (!ends(base, ".zip")) {
		snprintf(err, err_size, "%s: not a .zip or a mod's directory", base); return false;
	}
	bool mod = false;
	char top[256];
	if (bust_zip_read(clean, saw_mod, &mod, top, sizeof top, err, err_size) < 0) {
		return false;
	}
	if (!mod) {
		snprintf(err, err_size, "%s: no mod.bdat at its top: not a mod", base); return false;
	}
	blob b;
	if (!blob_read_file(&b, clean)) {
		snprintf(err, err_size, "%s: cannot be read", base); return false;
	}
	snprintf(name, name_size, "%.100s", base);
	snprintf(out, sizeof out, "%.1000s/%s", mods_dir, name);
	bool const ok = bust_write_file(out, b.data, b.size, false);
	blob_free(&b);
	if (!ok) {
		remove(out); snprintf(err, err_size, "%s: cannot be written", out);
	}
	return ok;
}

#endif
