/* content.c — see content.h. */
#include "content.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>

#include "lauxlib.h"
#include "lua.h"
#include "lua_util.h"

#include "../app/art_font.h"
#include "../app/paths.h"
#include "../extract/extract.h"
#include "../format/formats.h"
#include "../format/lang.h"
#include "../format/music.h"
#include "../format/xa.h"
#include "../game/exe.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "../model/dancer_gltf.h"
#include "../model/model.h"
#include "../pack/pack.h"
#include "api.h"
#include "bdat.h"
#include "bdat_lua.h"
#include "custom_stage.h"
#include "disc_params.h"
#include "menu.h"
#include "mod_files.h"
#include "mod_settings.h"
#include "rules.h"
#include "ui_style.h"

/* EXE tables (.claude/docs/mechanics/Timing.md, .claude/docs/decomp/f_8003586c.md) */


static bust_content g_content;

/* A dancer's definition is its own block, made when the content defines the dancer (13 KB each: the disc defines 14 of the
 * roster's 64 ids); an id without one reads as this empty definition, which nothing writes. */
static bust_char_def g_no_dancer;

static bust_char_def *dancer_at(bust_content const *const c, int const id)
{
	return id >= 0 && id < BUST_ROSTER_MAX && c->character[id] ? c->character[id] : &g_no_dancer;
}

bust_char_def const *bust_content_dancer(bust_content const *const c, int const id) { return dancer_at(c, id); }

/* The definition of an id the content being read defines. Without memory the dancer is left out: its definition is written
 * to a block of no id. */
static bust_char_def *dancer_new(bust_content *const c, int const id)
{
	static bust_char_def spill;
	if (!c->character[id]) {
		c->character[id] = bust_calloc(1, sizeof *c->character[id]);
	}
	return c->character[id] ? c->character[id] : &spill;
}

/* A stage's definition, a block of its own as a dancer's: the one in force read (empty where the content defines none),
 * the one being read made at its first use, and given back when the stage is left out. */
static bust_stage_def g_no_stage;

static bust_stage_def *stage_at(bust_content const *const c, int const id)
{
	return id >= 0 && id < BUST_STAGES_MAX && c->stage[id] ? c->stage[id] : &g_no_stage;
}

bust_stage_def const *bust_content_stage_def(bust_content const *const c, int const id) { return stage_at(c, id); }

static bust_stage_def *stage_new(bust_content *const c, int const id)
{
	static bust_stage_def spill;
	if (id < 0 || id >= BUST_STAGES_MAX) {
		return &spill;
	}
	if (!c->stage[id]) {
		c->stage[id] = bust_calloc(1, sizeof *c->stage[id]);
	}
	return c->stage[id] ? c->stage[id] : &spill;
}

/* The blocks a stage's definition owns: its floor's tiles, its cyclers, its tables. */
static void stage_parts_free(bust_stage_def *const d)
{
	if (!d) {
		return;
	}
	bust_free(d->floor.uv); bust_free(d->cyclers); bust_free(d->tables);
	d->floor.uv = d->floor.clut_rows = d->floor.bins = NULL;
	d->cyclers = NULL; d->tables = NULL;
}

/* A definition's block as the content read has it: the old block with the new one's bytes when both are of one length
 * (what reads it through a round keeps its address, as the definition keeps its own), else the new block. */
static void *part_kept(void *const old, size_t const old_bytes, void *const new, size_t const new_bytes)
{
	if (old && new && old_bytes == new_bytes) {
		memcpy(old, new, new_bytes);
		bust_free(new);
		return old;
	}
	bust_free(old);
	return new;
}

static void stage_drop(bust_content *const c, int const id)
{
	if (id >= 0 && id < BUST_STAGES_MAX) {
		stage_parts_free(c->stage[id]);
		bust_free(c->stage[id]);
		c->stage[id] = NULL;
	}
}

/* The option pages' tables, which a UI definition owns. */
static void ui_drop(bust_ui_def *const u)
{
	bust_free(u->opt_prims);
	bust_free(u->opt_texts);
	u->opt_prims = NULL; u->opt_texts = NULL;
	u->opt_prim_count = 0; u->opt_text_count = 0;
}

/* The content read becomes the one in force. A dancer's or a stage's definition stays where the last content had it (its
 * holders read the new one there); an id no longer defined reads empty. */
static void content_commit(bust_content *const c)
{
	ui_drop(&g_content.ui);
	bust_char_def *was[BUST_ROSTER_MAX];
	bust_stage_def *stage_was[BUST_STAGES_MAX];
	memcpy(was, g_content.character, sizeof was);
	memcpy(stage_was, g_content.stage, sizeof stage_was);
	g_content = *c;
	for (int i = 0; i < BUST_STAGES_MAX; i++) {
		if (!stage_was[i]) {
			continue;
		}
		if (c->stage[i]) {
			bust_stage_def *const o = stage_was[i], *const n = c->stage[i];
			size_t const ot = (size_t)o->floor.cols * o->floor.rows, nt = (size_t)n->floor.cols * n->floor.rows;
			n->floor.uv = part_kept(o->floor.uv, ot * 10, n->floor.uv, nt * 10);
			n->floor.clut_rows = n->floor.uv ? n->floor.uv + 8 * nt : NULL;
			n->floor.bins = n->floor.uv ? n->floor.uv + 9 * nt : NULL;
			n->cyclers = part_kept(o->cyclers, (size_t)o->cycler_count * sizeof *o->cyclers, n->cyclers, (size_t)n->cycler_count * sizeof *n->cyclers);
			n->tables = part_kept(o->tables, (size_t)o->table_count * sizeof *o->tables, n->tables, (size_t)n->table_count * sizeof *n->tables);
			*o = *n;
			bust_free(n);
		} else {
			stage_parts_free(stage_was[i]);
			memset(stage_was[i], 0, sizeof *stage_was[i]);
		}
		g_content.stage[i] = stage_was[i];
	}
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		if (!was[i]) {
			continue;
		}
		if (c->character[i]) {
			*was[i] = *c->character[i];
			bust_free(c->character[i]);
		} else {
			memset(was[i], 0, sizeof *was[i]);
		}
		g_content.character[i] = was[i];
	}
}
static bust_script *g_runtime;
static unsigned g_runtime_gen;   /* bumped each time the runtime is made again (a language change) */
static char g_engine_dir[1024];

bust_content const *bust_content_get(void) { return &g_content; }
static int g_generation;
int bust_content_generation(void) { return g_generation; }

static bust_table_def const *table(char const *const stage_code, char const *name)
{
	if (!g_content.loaded || !stage_code || !name) {
		return NULL;
	}
	for (int i = 0; i < g_content.stage_count; i++) {
		bust_stage_def const *d = stage_at(&g_content, i);
		if (strcmp(d->code, stage_code)) {
			continue;
		}
		for (int k = 0; k < d->table_count; k++) {
			if (!strcmp(d->tables[k].name, name)) {
				return &d->tables[k];
			}
		}
	}
	return NULL;
}

u16 const *bust_content_table16(char const *const stage_code, char const *name, int *const count)
{
	bust_table_def const *t = table(stage_code, name);
	if (count) {
		*count = t ? t->count : 0;
	}
	return t ? t->v16 : NULL;
}

u8 const *bust_content_table8(char const *const stage_code, char const *name, int *count)
{
	bust_table_def const *t = table(stage_code, name);
	if (count) {
		*count = t ? t->count : 0;
	}
	return t ? t->v8 : NULL;
}

int bust_content_light_retargets(char const *code, bust_light_retarget const **const out)
{
	if (!g_content.loaded || !code) {
		return 0;
	}
	for (int i = 0; i < g_content.stage_count; i++) {
		if (!strcmp(stage_at(&g_content, i)->code, code)) {
			if (out) {
				*out = stage_at(&g_content, i)->retargets;
			}
			return stage_at(&g_content, i)->retarget_count;
		}
	}
	return 0;
}

bool bust_stage_has_module(char const *const stage_code, bust_stage_module m)
{
	for (int i = 0; g_content.loaded && stage_code && i < g_content.stage_count; i++) {
		if (!strcmp(stage_at(&g_content, i)->code, stage_code)) {
			return (stage_at(&g_content, i)->modules >> (unsigned)m) & 1u;
		}
	}
	return false;
}

int bust_stage_module_params(char const *const stage_code, bust_stage_module m, char const *key, s32 *const out, int const max)
{
	for (int i = 0; g_content.loaded && stage_code && i < g_content.stage_count; i++) {
		bust_stage_def const *d = stage_at(&g_content, i);
		if (strcmp(d->code, stage_code)) {
			continue;
		}
		for (int k = 0; k < d->param_count; k++) {
			if (d->param[k].module == (u8)m && !strcmp(d->param[k].key, key)) {
				int n = d->param[k].n < max ? d->param[k].n : max;
				for (int j = 0; j < n; j++) {
					out[j] = d->param[k].v[j];
				}
				return n;
			}
		}
	}
	return 0;
}

s32 bust_stage_module_param(char const *const stage_code, bust_stage_module m, char const *key, s32 const def)
{
	s32 v;
	return bust_stage_module_params(stage_code, m, key, &v, 1) ? v : def;
}

bust_char_def const *bust_content_character(char const *code)
{
	if (!g_content.loaded || !code) {
		return NULL;
	}
	if (!code[0]) {
		return NULL;
	}
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		if (!strcmp(dancer_at(&g_content, i)->code, code)) {
			return dancer_at(&g_content, i);
		}
	}
	return NULL;
}

bust_char_def const *bust_content_character_id(int const id)
{
	if (!g_content.loaded || id < 0 || id >= BUST_ROSTER_MAX || !dancer_at(&g_content, id)->code[0]) {
		return NULL;
	}
	return dancer_at(&g_content, id);
}

int bust_dancer_stage(int const id)
{
	bust_char_def const *d = bust_content_character_id(id);
	return d ? d->stage_id : id >= 0 && id < BUST_CONTENT_STAGES ? id : -1;
}

int bust_dancer_mirror_id(int const id)
{
	bust_char_def const *d = bust_content_character_id(id);
	int const as = d && d->mirror_as[0] ? bust_roster_id(d->mirror_as) : -1;
	return as >= 0 ? as : id;
}

int bust_stage_dancer(int stage)
{
	if (!g_content.loaded) {
		return stage >= 0 && stage < BUST_CONTENT_STAGES ? stage : -1;
	}
	if (stage < 0 || stage >= g_content.stage_count || !stage_at(&g_content, stage)->code[0]) {
		return -1;
	}
	bust_char_def const *own = bust_content_character(stage_at(&g_content, stage)->code);
	if (own) {
		return own->id;
	}
	int const base = stage_at(&g_content, stage)->base;
	if (base != stage && base >= 0 && base < g_content.stage_count) {
		own = bust_content_character(stage_at(&g_content, base)->code);
		if (own) {
			return own->id;
		}
	}
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		if (dancer_at(&g_content, i)->code[0] && dancer_at(&g_content, i)->stage_id == stage) {
			return i;
		}
	}
	return -1;
}

bust_stage_def const *bust_content_stage(int const id)
{
	if (!g_content.loaded || id < 0 || id >= g_content.stage_count || !stage_at(&g_content, id)->code[0]) {
		return NULL;
	}
	return stage_at(&g_content, id);
}

int bust_content_stage_count(void) { return g_content.loaded ? g_content.stage_count : 0; }

char const *bust_stage_code(int const id)
{
	if (g_content.loaded && id >= 0 && id < g_content.stage_count) {
		return stage_at(&g_content, id)->code;
	}
	return id >= 0 && id < BUST_CONTENT_STAGES ? bust_roster_codes[id] : "";
}

char const *bust_content_song_title(int const channel)
{
	if (g_content.loaded && channel >= 0 && channel < g_content.stage_count && stage_at(&g_content, channel)->song[0]) {
		return stage_at(&g_content, channel)->song;
	}
	return bust_stage_code(channel);
}

int bust_stage_base(int const id)
{
	if (g_content.loaded && id >= 0 && id < g_content.stage_count) {
		return stage_at(&g_content, id)->base;
	}
	return id >= 0 && id < BUST_CONTENT_STAGES ? id : -1;
}

bool bust_stage_camera_special(int const id)
{
	bust_stage_def const *d = bust_content_stage(id);
	return d && d->camera_special;
}

int bust_stage_world_div(int const id)
{
	bust_stage_def const *d = bust_content_stage(id);
	return d && d->world_div > 1 ? d->world_div : 1;
}

/* A light retarget's triggers, as the stage files name them. */
static char const *const TRIGGERS[] = { "tier1", "tier_not1", "tier2_early", "tier2_late", "flicker_a", "flicker_b", "prop" };
char const *bust_light_trigger_name(int trigger)
{
	return trigger >= 0 && trigger < (int)(sizeof TRIGGERS / sizeof TRIGGERS[0]) ? TRIGGERS[trigger] : NULL;
}

/* The stage files' three lights in the order of the light set, and the frontend's Dance View labels in the order of the
 * registry's. */
static char const *const LIGHT_NAMES[3] = { "light1", "light2", "light0" };
char const *bust_light_key_name(int i) { return LIGHT_NAMES[i]; }
static char const *const VIEW_LABELS[BUST_VIEW_LABELS] = { "route", "no_fmt", "speed", "camera", "random", "camera2", "move",
	"display", "cross_label", "zoom_out", "zoom_in", "back" };
char const *bust_view_label_key(int i) { return VIEW_LABELS[i]; }

static void lower(char const *const in, char *const out, size_t n)
{
	size_t i = 0;
	for (; in[i] && i + 1 < n; i++) {
		out[i] = (char)(in[i] >= 'A' && in[i] <= 'Z' ? in[i] - 'A' + 'a' : in[i]);
	}
	out[i] = 0;
}

/* The content's song table (music.bdat), else the built-in one. */
static void load_music(char const *dir)
{
	char path[1200], err[256];
	snprintf(path, sizeof path, "%s/music.bdat", dir);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f) {
		bust_xa_set_songs(NULL, 0); return;
	}
	static bust_xa_song songs[BUST_XA_SONGS];
	int n = 0;
	int const sec = bdat_section(f, "songs");
	for (int r = 0; r < bdat_rows(f, sec); r++) {
		if (n >= BUST_XA_SONGS) {
			break;
		}
		char t[4][16];
		for (int c = 0; c < 4; c++) {
			bdat_row_text(f, sec, r, c, t[c], sizeof t[c]);
		}
		if (atoi(t[0]) != n) {
			break;   /* in song order, none skipped */
		}
		songs[n++] = (bust_xa_song){ (u8)atoi(t[1]), (u8)atoi(t[2]), (u16)atoi(t[3]) };
	}
	bdat_free(f);
	bust_xa_set_songs(songs, n);
}

/* The root's recorded region; BUST_REGION_COUNT without a record (a root older than the record: PAL's default stands). */
static bust_region dir_edition(char const *dir)
{
	char path[1024], err[256], name[32] = "";
	snprintf(path, sizeof path, "%s/edition.bdat", dir);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f) {
		return BUST_REGION_COUNT;
	}
	int sec = bdat_section(f, "edition");
	if (sec >= 0) {
		bdat_text(f, sec, "region", name, sizeof name);
	}
	bdat_free(f);
	return bust_region_by_name(name);
}

/* The language's directory under the content root: language-e, language-f .. */
void bust_content_language_dir(char const *const root, char *const out, size_t n)
{
	snprintf(out, n, "%s/language-%c", root, bust_lang_letter() | 0x20);
}

/* ---- loading ---------------------------------------------------------------------------------------------------- */

typedef struct {
	lua_State *L;
	char where[96];
	bool ok;
} reader;

static void fail(reader *r, char const *const field, char const *const what)
{
	if (r->ok) {
		bust_errorf("content: %s.%s: %s\n", r->where, field, what);
	}
	r->ok = false;
}

static lua_Integer get_int(reader *r, int t, char const *const field)
{
	lua_getfield(r->L, t, field);
	int isnum = 0;
	lua_Integer v = lua_tointegerx(r->L, -1, &isnum);
	if (!isnum) {
		fail(r, field, "an integer is required");
	}
	lua_pop(r->L, 1);
	return v;
}

static void get_str(reader *r, int t, char const *const field, char *const out, size_t n)
{
	lua_getfield(r->L, t, field);
	char const *s = lua_tostring(r->L, -1);
	if (!s) {
		fail(r, field, "a string is required");
	}
	snprintf(out, n, "%s", s ? s : "");
	lua_pop(r->L, 1);
}

/* Pushes the table field; false (nothing pushed) if it is not a table. */
static bool get_table(reader *r, int t, char const *const field)
{
	lua_getfield(r->L, t, field);
	if (lua_istable(r->L, -1)) {
		return true;
	}
	lua_pop(r->L, 1);
	fail(r, field, "a table is required");
	return false;
}

static int get_ints(reader *r, int t, char const *const field, int *const out, int const max)
{
	if (!get_table(r, t, field)) {
		return 0;
	}
	lua_Integer n = luaL_len(r->L, -1);
	if (n > max) {
		fail(r, field, "too many"); n = max;
	}
	for (lua_Integer k = 1; k <= n; k++) {
		lua_rawgeti(r->L, -1, k); out[k - 1] = (int)lua_tointeger(r->L, -1); lua_pop(r->L, 1);
	}
	lua_pop(r->L, 1);
	return (int)n;
}

/* A list of rows of `cols` items, up to `max`: item `si` a string (into `str`, BUST_UI_STR each; -1: none), the rest integers. */
static int get_string_rows(reader *r, int t, char const *const field, int const cols, int const si, int *const ints, char (*str)[BUST_UI_STR], int const max)
{
	if (!get_table(r, t, field)) {
		return 0;
	}
	int const lt = lua_gettop(r->L);
	lua_Integer n = luaL_len(r->L, lt);
	if (n > max) {
		fail(r, field, "too many rows"); n = max;
	}
	for (lua_Integer i = 1; i <= n && r->ok; i++) {
		lua_rawgeti(r->L, lt, i);
		if (!lua_istable(r->L, -1) || luaL_len(r->L, -1) != cols) {
			fail(r, field, "a row of the wrong size");
		}
		for (int k = 0; k < cols && r->ok; k++) {
			lua_rawgeti(r->L, -1, k + 1);
			if (k == si) {
				char const *v = lua_tostring(r->L, -1);
				if (!v || strlen(v) >= BUST_UI_STR) {
					fail(r, field, "a string of up to 31 bytes is required");
				} else {
					snprintf(str[i - 1], BUST_UI_STR, "%s", v);
				}
			} else {
				ints[(i - 1) * cols + k] = (int)lua_tointeger(r->L, -1);
			}
			lua_pop(r->L, 1);
		}
		lua_pop(r->L, 1);
	}
	lua_settop(r->L, lt - 1);
	return (int)n;
}

/* A list of integer rows of `cols` integers each (`n_out` the count read, up to `max`). */
static void get_rows(reader *r, int t, char const *const field, int *const out, int cols, int const max, int *const n_out)
{
	*n_out = get_string_rows(r, t, field, cols, -1, out, NULL, max);
}

static char g_content_dir[1100];   /* the language's directory (bust_content_ensure) */
static char g_shared_dir[1024];   /* the shared content's directory (bust_content_ensure): the .bdat files under it */

/* One dancer's integer key into out (exactly n values when `exact`, else up to n): the count, or -1 (with the error) when
 * it is malformed; 0 when absent. */
static int dancer_ints(bdat const *f, int sec, char const *key, s64 *const out, int n, bool const exact, s64 const lo, s64 const hi, char *const err, size_t const es)
{
	if (!bdat_has(f, sec, key)) {
		return 0;
	}
	int const got = bdat_ints(f, sec, key, out, n);
	char msg[160];
	if (got < 0 || (exact && got != n)) {
		snprintf(msg, sizeof msg, exact ? "%s: %d integers are required" : "%s: integers are required", key, n);
		bdat_fail(f, bdat_key_line(f, sec, key), err, es, msg);
		return -1;
	}
	for (int k = 0; k < got; k++) {
		if (out[k] < lo || out[k] > hi) {
			snprintf(msg, sizeof msg, "%s: values %lld .. %lld are required", key, (long long)lo, (long long)hi);
			bdat_fail(f, bdat_key_line(f, sec, key), err, es, msg);
			return -1;
		}
	}
	return got;
}

/* A table's rows of `cols` integers into out (at most max rows): the count, or -1 (with the error). */
static int dancer_rows(bdat const *f, char const *table, s64 *const out, int cols, int const max, char *const err, size_t const es)
{
	int sec = bdat_section(f, table);
	if (sec < 0) {
		return 0;
	}
	char msg[160];
	if (bdat_columns(f, sec) != cols) {
		snprintf(msg, sizeof msg, "[%s] has %d columns, %d are required", table, bdat_columns(f, sec), cols);
		bdat_fail(f, 0, err, es, msg);
		return -1;
	}
	int n = bdat_rows(f, sec);
	if (n > max) {
		snprintf(msg, sizeof msg, "[%s]: at most %d rows", table, max); bdat_fail(f, bdat_row_line(f, sec, max), err, es, msg); return -1;
	}
	for (int i = 0; i < n; i++) {
		if (bdat_row_ints(f, sec, i, out + (size_t)i * cols, cols) != cols) {
			bdat_fail(f, bdat_row_line(f, sec, i), err, es, "integers are required");
			return -1;
		}
	}
	return n;
}

/* One dancer's file (dancers/<code>.bdat, .claude/docs/engine/CONTENT.md) into d. */
/* A dancer's values before its file's: the EXE's defaults where a dancer has no entry. */
static void dancer_defaults(bust_char_def *d)
{
	d->stand.x = 0x310;
	d->result_shot.clip = -1;
	d->sets_unlock = d->needs_unlock = -1;
	d->signature_row = d->steal_clip = -1;
	d->needs_clear = -1;
	d->announce_p2 = 1;
	d->loading_name_x[0] = 0x180; d->loading_name_x[1] = 0x80;
	d->attack_tex = -1;
}

/* A glTF dancer's own file: [dancer] model (costume A, and B unless model_b), unit, and [clips: slot animation] (a slot by
 * number or label), the paths relative to the file. Clears what a base's generated tables index by the disc body's nodes
 * (the rig, the hand swaps, the shadow lists, the blinks and palette copies, the node maps): a glTF body has its own. */
static bool read_gltf_dancer(bdat const *f, char const *const file, bust_char_def *d, char *const err, size_t const es)
{
	int ds = bdat_section(f, "dancer");
	char m[2][200] = { "", "" };
	if (ds < 0 || !bdat_text(f, ds, "model", m[0], sizeof m[0]) || !m[0][0]) {
		return true;
	}
	bdat_text(f, ds, "model_b", m[1], sizeof m[1]);
	char dir[1024];
	snprintf(dir, sizeof dir, "%.1000s", file);
	char *const sl = strrchr(dir, '/');
	if (sl) {
		*sl = 0;
	} else {
		snprintf(dir, sizeof dir, ".");
	}
	for (int k = 0; k < 2; k++) {
		char const *const src = m[k][0] ? m[k] : m[0];
		if (src[0] == '/') {
			snprintf(d->model[k], sizeof d->model[k], "%.250s", src);
		} else {
			snprintf(d->model[k], sizeof d->model[k], "%.150s/%.100s", dir, src);
		}
	}
	double unit = 1.0;
	char ut[32] = "";
	if (bdat_text(f, ds, "unit", ut, sizeof ut) && ut[0]) {
		char *e;
		unit = strtod(ut, &e);
		if (*e || !(unit > 0)) {
			bdat_fail(f, 0, err, es, "unit: a positive number is required"); return false;
		}
	}
	d->model_unit = (f32)unit;
	char sk[16] = "";
	bdat_text(f, ds, "skinning", sk, sizeof sk);
	if (sk[0] && strcmp(sk, "smooth") && strcmp(sk, "rigid")) {
		bdat_fail(f, 0, err, es, "skinning: rigid or smooth"); return false;
	}
	d->model_smooth = !strcmp(sk, "smooth");
	memset(d->clip_anim, 0, sizeof d->clip_anim);
	int const cs = bdat_section(f, "clips");
	if (cs >= 0 && bdat_columns(f, cs) != 2) {
		bdat_fail(f, 0, err, es, "[clips: slot animation] is required"); return false;
	}
	for (int i = 0; cs >= 0 && i < bdat_rows(f, cs); i++) {
		char slot[32], anim[32];
		bdat_row_text(f, cs, i, 0, slot, sizeof slot);
		bdat_row_text(f, cs, i, 1, anim, sizeof anim);
		char *e;
		long v = strtol(slot, &e, 0);
		int const sn = *e || e == slot ? bust_dancer_clip_slot(slot) : (int)v;
		if (sn < 0 || sn >= BUST_DANCER_CLIP_SLOTS) {
			bdat_fail(f, bdat_row_line(f, cs, i), err, es, "a clip slot 0 .. 83 or its label"); return false;
		}
		snprintf(d->clip_anim[sn], sizeof d->clip_anim[sn], "%s", anim);
	}
	d->sound_count = 0;
	int ss = bdat_section(f, "sounds");
	if (ss >= 0 && bdat_columns(f, ss) < 2) {
		bdat_fail(f, 0, err, es, "[sounds: cue file volume] is required"); return false;
	}
	for (int i = 0; ss >= 0 && i < bdat_rows(f, ss) && d->sound_count < BUST_DANCER_SOUNDS; i++) {
		s64 cue = 0, vol = 100;
		char w[8], file2[200] = "";
		if (bdat_row_value(f, ss, i, 0, &cue, w, sizeof w) != BDAT_INT || cue < 0 || cue > 0xffff || !bdat_row_text(f, ss, i, 1, file2, sizeof file2) || !file2[0]) {
			bdat_fail(f, bdat_row_line(f, ss, i), err, es, "a sound is a cue id 0 .. 0xffff, a file and a volume 0 .. 127");
			return false;
		}
		if (bdat_row_value(f, ss, i, 2, &vol, w, sizeof w) != BDAT_INT || vol < 0 || vol > 127) {
			vol = 100;
		}
		int const k = d->sound_count++;
		d->sound_cue[k] = (u16)cue;
		d->sound_volume[k] = (u8)vol;
		if (file2[0] == '/') {
			snprintf(d->sound_file[k], sizeof d->sound_file[k], "%.250s", file2);
		} else {
			snprintf(d->sound_file[k], sizeof d->sound_file[k], "%.150s/%.100s", dir, file2);
		}
	}
	d->hand_count = d->shadow_count = d->shadow_write_count = d->blink_count = d->palette_copy_count = 0;
	d->rig_count = d->rig_write_count = 0;
	d->has_node_map = d->has_companion_node_map = false;
	d->head_nodes[0] = d->head_nodes[1] = 0;
	return true;
}

static bool load_dancer(bdat const *f, bust_char_def *d, char *const err, size_t const es)
{
	int const sec = bdat_section(f, "dancer");
	if (sec < 0) {
		bdat_fail(f, 0, err, es, "a [dancer] section is required"); return false;
	}
	dancer_defaults(d);
	if (!bdat_text(f, sec, "code", d->code, sizeof d->code)) {
		bdat_fail(f, 0, err, es, "code is required"); return false;
	}
	s64 v[64];
	if (dancer_ints(f, sec, "scale", v, 1, true, 1, 0xffff, err, es) != 1) {
		bdat_fail(f, 0, err, es, "scale is required"); return false;
	}
	d->scale = (int)v[0];
	bdat_text(f, sec, "name", d->name, sizeof d->name);
	if (dancer_ints(f, sec, "announce", v, 2, true, 0, 0xffff, err, es) == 2) {
		d->announce[0] = (u16)v[0]; d->announce[1] = (u16)v[1];
	}
	int n = dancer_ints(f, sec, "voices", v, 4, false, 0, 0xffff, err, es);
	if (n > 0) {
		d->voice_count = n;
		for (int k = 0; k < n; k++) {
			d->voices[k] = (int)v[k];
		}
	}
	if (dancer_ints(f, sec, "node_map", v, 30, true, -1, 127, err, es) == 30) {
		for (int k = 0; k < 30; k++) {
			d->node_map[k] = (s8)v[k];
		}
		d->has_node_map = true;
	}
	if (dancer_ints(f, sec, "companion_node_map", v, 30, true, -1, 127, err, es) == 30) {
		for (int k = 0; k < 30; k++) {
			d->companion_node_map[k] = (s8)v[k];
		}
		d->has_companion_node_map = true;
	}
	if (dancer_ints(f, sec, "head_nodes", v, 2, true, 0, 255, err, es) == 2) {
		d->head_nodes[0] = (u8)v[0]; d->head_nodes[1] = (u8)v[1];
	}
	n = dancer_ints(f, sec, "shadow_nodes", v, BUST_SHADOW_PIECES, false, 0, 255, err, es);
	if (n > 0) {
		d->shadow_count = n;
		for (int k = 0; k < n; k++) {
			d->shadow_nodes[k] = (u8)v[k];
		}
	}
	d->blink_b = bdat_int(f, sec, "blink_b", 0) != 0;
	{
		s64 const fr = bdat_int(f, sec, "frame_rands", 0);
		d->frame_rands = (u8)(fr < 0 ? 0 : fr > 8 ? 8 : fr);
	}
	{   /* the costumes: A / B, player 1 / 2, their texture and mesh files */
		int const cs = bdat_section(f, "costumes");
		int seen = 0;
		for (int i = 0; i < bdat_rows(f, cs); i++) {
			char costume[4], player[4];
			bdat_row_text(f, cs, i, 0, costume, sizeof costume);
			bdat_row_text(f, cs, i, 1, player, sizeof player);
			int c = !strcmp(costume, "A") ? 0 : !strcmp(costume, "B") ? 1 : -1, sd = atoi(player) - 1;
			if (bdat_columns(f, cs) != 4 || c < 0 || sd < 0 || sd > 1) {
				bdat_fail(f, bdat_row_line(f, cs, i), err, es, "costume A or B, player 1 or 2"); return false;
			}
			bdat_row_text(f, cs, i, 2, d->texture[c][sd], sizeof d->texture[c][sd]);
			bdat_row_text(f, cs, i, 3, d->mesh[c][sd], sizeof d->mesh[c][sd]);
			seen |= 1 << (2 * c + sd);
		}
		if (seen != 15) {
			bdat_fail(f, 0, err, es, "[costumes] needs A and B for players 1 and 2"); return false;
		}
	}
	static s64 rows[BUST_RIG_NODES * 9];
	n = dancer_rows(f, "cue_chance", rows, 2, 4, err, es);
	if (n < 0) {
		return false;
	}
	d->cue_chance_count = n;
	for (int k = 0; k < n; k++) {
		d->cue_chance[k][0] = (u16)rows[2 * k]; d->cue_chance[k][1] = (u16)rows[2 * k + 1];
	}
	n = dancer_rows(f, "hand_swaps", rows, 3, BUST_CONTENT_HAND_SWAPS, err, es);
	if (n < 0) {
		return false;
	}
	for (int k = 0; k < n; k++) {
		if (rows[3 * k] < 0 || rows[3 * k] > 0xffff || rows[3 * k + 1] < 0 || rows[3 * k + 1] > 255 || rows[3 * k + 2] < 0 || rows[3 * k + 2] > 255) {
			bdat_fail(f, bdat_row_line(f, bdat_section(f, "hand_swaps"), k), err, es, "a command and two nodes are required");
			return false;
		}
		d->hands[k].cmd = (u16)rows[3 * k]; d->hands[k].parent = (u8)rows[3 * k + 1]; d->hands[k].child = (u8)rows[3 * k + 2];
	}
	d->hand_count = n;
	n = dancer_rows(f, "rig", rows, 5, BUST_RIG_NODES, err, es);
	if (n < 0) {
		return false;
	}
	for (int k = 0; k < n; k++) {
		s64 const *r = rows + 5 * k;
		bool ok = r[0] == k;
		for (int c = 1; c < 5; c++) {
			ok = ok && r[c] >= -1 && r[c] < n;
		}
		if (!ok) {
			bdat_fail(f, bdat_row_line(f, bdat_section(f, "rig"), k), err, es, "the node's index, then node ids or -1"); return false;
		}
		d->rig[k].child = (s8)r[1]; d->rig[k].sibling = (s8)r[2]; d->rig[k].mat = (s8)r[3]; d->rig[k].rest = (s8)r[4];
	}
	d->rig_count = n;
	if (d->rig_count) {
		static s64 wv[BUST_RIG_WRITES * 4];
		n = dancer_rows(f, "rig_writes", wv, 4, BUST_RIG_WRITES, err, es);
		if (n < 0) {
			return false;
		}
		for (int k = 0; k < n; k++) {
			if (wv[4 * k + 1] < 0 || wv[4 * k + 1] >= d->rig_count || wv[4 * k + 2] < 0 || wv[4 * k + 2] > 3 || wv[4 * k + 3] < -1 || wv[4 * k + 3] >= d->rig_count) {
				bdat_fail(f, bdat_row_line(f, bdat_section(f, "rig_writes"), k), err, es, "a node, a field 0..3 and a node or -1 are required");
				return false;
			}
			d->rig_writes[k].cmd = (u32)wv[4 * k]; d->rig_writes[k].node = (u8)wv[4 * k + 1];
			d->rig_writes[k].field = (u8)wv[4 * k + 2]; d->rig_writes[k].value = (s8)wv[4 * k + 3];
		}
		d->rig_write_count = n;
	}
	n = dancer_rows(f, "palette_copies", rows, 3, 4, err, es);
	if (n < 0) {
		return false;
	}
	for (int k = 0; k < n; k++) {
		for (int c = 0; c < 3; c++) {
			d->palette_copies[k][c] = (u8)rows[3 * k + c];
		}
	}
	d->palette_copy_count = n;
	n = dancer_rows(f, "blinks", rows, 9, BUST_CONTENT_BLINKS, err, es);
	if (n < 0) {
		return false;
	}
	for (int k = 0; k < n; k++) {
		s64 const *r = rows + 9 * k;
		bust_blink_copy *b = &d->blinks[k];
		b->cmd = (u16)r[0]; b->src_tim = (u8)r[1]; b->sx = (s16)r[2]; b->sy = (s16)r[3]; b->w = (s16)r[4]; b->h = (s16)r[5];
		b->dst_tim = (u8)r[6]; b->dx = (s16)r[7]; b->dy = (s16)r[8];
		if (r[0] < 0x65 || r[0] > 0x6d || r[1] < 0 || r[1] > 2 || r[6] < 0 || r[6] > 1) {
			bdat_fail(f, bdat_row_line(f, bdat_section(f, "blinks"), k), err, es, "commands 0x65..0x6d from own TIMs 0..2 to 0 or 1 are required");
			return false;
		}
	}
	d->blink_count = n;
	n = dancer_rows(f, "shadow_writes", rows, 3, BUST_CONTENT_HAND_SWAPS, err, es);
	if (n < 0) {
		return false;
	}
	for (int k = 0; k < n; k++) {
		if (rows[3 * k + 1] < 0 || rows[3 * k + 1] >= BUST_SHADOW_PIECES) {
			bdat_fail(f, bdat_row_line(f, bdat_section(f, "shadow_writes"), k), err, es, "a piece below 20 is required");
			return false;
		}
		d->shadow_writes[k].cmd = (u32)rows[3 * k]; d->shadow_writes[k].piece = (u8)rows[3 * k + 1]; d->shadow_writes[k].node = (u8)rows[3 * k + 2];
	}
	d->shadow_write_count = n;
	int const at = bdat_section(f, "attack");
	if (at >= 0) {
		d->attack_tex = (int)bdat_int(f, at, "texture", -1);
		d->attack_common = d->attack_tex < 0;
		if (dancer_ints(f, at, "frames", v, 28, true, 0, 255, err, es) != 28) {
			bdat_fail(f, 0, err, es, "attack frames: 14 u v pairs are required"); return false;
		}
		for (int k = 0; k < 28; k++) {
			d->attack_uv[k / 2][k % 2] = (u8)v[k];
		}
		if (dancer_ints(f, at, "origin", v, 2, true, 0, 255, err, es) != 2) {
			bdat_fail(f, 0, err, es, "attack origin: u v is required"); return false;
		}
		d->attack_origin[0] = (u8)v[0]; d->attack_origin[1] = (u8)v[1];
		if (dancer_ints(f, at, "vectors", v, 6, true, -32768, 32767, err, es) != 6) {
			bdat_fail(f, 0, err, es, "attack vectors: 6 integers are required"); return false;
		}
		for (int k = 0; k < 6; k++) {
			d->attack_vec[k / 3][k % 3] = (s16)v[k];
		}
		if (dancer_ints(f, at, "rows", v, 4, true, 0, 255, err, es) != 4) {
			bdat_fail(f, 0, err, es, "attack rows: 4 integers are required"); return false;
		}
		for (int k = 0; k < 4; k++) {
			d->attack_rows[k] = (u8)v[k];
		}
		if (dancer_ints(f, at, "table", v, 14, true, -32768, 32767, err, es) == 14) {
			for (int k = 0; k < 14; k++) {
				d->attack_tab[k] = (s16)v[k];
			}
		}
		if (dancer_ints(f, at, "cells", v, 64, true, -32768, 32767, err, es) == 64) {
			for (int k = 0; k < 64; k++) {
				d->attack_cells[k / 4][k % 4] = (s16)v[k];
			}
		}
		if (dancer_ints(f, at, "points", v, 12, true, -32768, 32767, err, es) == 12) {
			for (int k = 0; k < 12; k++) {
				d->attack_points[k / 3][k % 3] = (s16)v[k];
			}
		}
	}
	return !err[0];
}

/* The dancers: dancers/dancers.bdat lists the disc's (id code; ids 0 .. 13, the EXE's), each in dancers/<code>.bdat; then
 * the custom dancers of data/roster.bdat ([dancers: code base]) from id 14, each a copy of its base with its own code,
 * its traits in data/dancers/<code>.bdat like any dancer's and, there too, its own `scale` and [costumes] files. A dancer
 * whose file is missing or malformed is left out (reported); the load goes on. */
static bool load_characters(bust_script const *s, bust_content *c)
{
	(void)s;
	char path[1200], err[300] = "";
	snprintf(path, sizeof path, "%s/dancers/dancers.bdat", g_shared_dir);
	bdat *list = bdat_load(path, err, sizeof err);
	if (!list) {
		bust_warnf("content: %s: no dancers\n", err[0] ? err : "no dancers/dancers.bdat");
	}
	int sec = list ? bdat_section(list, "dancers") : -1;
	if (list && bdat_columns(list, sec) != 2) {
		bust_errorf("content: %s: [dancers: id code] is required\n", path); sec = -1;
	}
	for (int i = 0; sec >= 0 && i < bdat_rows(list, sec); i++) {
		char code[8], low[8];
		bdat_row_text(list, sec, i, 0, code, sizeof code);
		int const id = atoi(code);
		bdat_row_text(list, sec, i, 1, code, sizeof code);
		if (id < 0 || id >= BUST_ROSTER_DISC || dancer_at(c, id)->code[0]) {
			bust_errorf("content: %s:%d: a new id 0 .. 13 is required (the row is left out)\n", path, bdat_row_line(list, sec, i)); continue;
		}
		lower(code, low, sizeof low);
		snprintf(path, sizeof path, "%s/dancers/%s.bdat", g_shared_dir, low);
		err[0] = 0;
		bdat *f = bdat_load(path, err, sizeof err);
		if (!f) {
			bust_errorf("content: dancer %s is left out: %s\n", code, err[0] ? err : "its file is missing"); continue;
		}
		static bust_char_def d;
		memset(&d, 0, sizeof d);
		d.id = id;
		d.stage_id = -1;
		bool ok = load_dancer(f, &d, err, sizeof err);
		if (ok && strcmp(d.code, code)) {
			bdat_fail(f, 0, err, sizeof err, "its code is not the list's"); ok = false;
		}
		if (ok) {
			ok = bust_rules_load_dancer(f, id, err, sizeof err);
		}
		bdat_free(f);
		if (!ok) {
			bust_errorf("content: dancer %s is left out: %s\n", code, err); continue;
		}
		{   /* a hand file (a mod's) may give the dancer a glTF body */
			char rel[64], hp[1200];
			snprintf(rel, sizeof rel, "data/dancers/%s.bdat", low);
			bust_engine_file(rel, hp, sizeof hp);
			bdat *const hf = bdat_load(hp, err, sizeof err);
			if (hf && !read_gltf_dancer(hf, hp, &d, err, sizeof err)) {
				bust_warnf("content: dancer %s keeps its disc body: %s\n", code, err);
			}
			bdat_free(hf);
			err[0] = 0;
		}
		*dancer_new(c, id) = d;
	}
	bdat_free(list);
	/* the custom dancers */
	bust_engine_file("data/roster.bdat", path, sizeof path);
	err[0] = 0;
	bdat *const ro = bdat_load(path, err, sizeof err);
	if (!ro && err[0]) {
		bust_errorf("content: %s\n", err);
	}
	sec = ro ? bdat_section(ro, "dancers") : -1;
	if (ro && sec >= 0 && bdat_columns(ro, sec) != 2) {
		bust_errorf("content: %s: [dancers: code base] is required\n", path); sec = -1;
	}
	int next = BUST_ROSTER_DISC;
	for (int i = 0; sec >= 0 && i < bdat_rows(ro, sec); i++) {
		char code[8], base[8], low[8], hp[1200], rel[64];
		bdat_row_text(ro, sec, i, 0, code, sizeof code);
		bdat_row_text(ro, sec, i, 1, base, sizeof base);
		int bi = -1;
		bool dup = false;
		for (int k = 0; k < BUST_ROSTER_MAX; k++) {
			if (dancer_at(c, k)->code[0] && !strcmp(dancer_at(c, k)->code, base)) {
				bi = k;
			}
			if (dancer_at(c, k)->code[0] && !strcmp(dancer_at(c, k)->code, code)) {
				dup = true;
			}
		}
		bool const no_base = !strcmp(base, "-");   /* a glTF dancer of its own (its file names its model) */
		if ((bi < 0 && !no_base) || dup || !code[0] || next >= BUST_ROSTER_MAX) {
			bust_errorf("content: %s:%d: custom dancer %s is left out: %s\n", path, bdat_row_line(ro, sec, i), code,
				dup ? "the code is taken" : bi < 0 ? "its base is not a dancer of this content" : "the roster is full");
			continue;
		}
		bust_char_def *d = dancer_new(c, next);
		if (no_base) {
			memset(d, 0, sizeof *d);
			dancer_defaults(d);
			d->scale = 131;
			d->stage_id = -1;
		} else {
			*d = *dancer_at(c, bi);
			snprintf(d->base, sizeof d->base, "%s", base);
		}
		d->id = next;
		snprintf(d->code, sizeof d->code, "%s", code);
		d->name[0] = d->select_name[0] = 0;
		/* its own scale and files, from its hand file */
		lower(code, low, sizeof low);
		snprintf(rel, sizeof rel, "data/dancers/%s.bdat", low);
		bust_engine_file(rel, hp, sizeof hp);
		err[0] = 0;
		bdat *const hf = bdat_load(hp, err, sizeof err);
		if (hf) {
			int const ds = bdat_section(hf, "dancer"), cs = bdat_section(hf, "costumes");
			s64 v;
			if (ds >= 0 && bdat_ints(hf, ds, "scale", &v, 1) == 1 && v > 0 && v <= 0xffff) {
				d->scale = (int)v;
			}
			for (int k = 0; cs >= 0 && bdat_columns(hf, cs) == 4 && k < bdat_rows(hf, cs); k++) {
				char costume[4], player[4];
				bdat_row_text(hf, cs, k, 0, costume, sizeof costume);
				bdat_row_text(hf, cs, k, 1, player, sizeof player);
				int const cc = !strcmp(costume, "A") ? 0 : !strcmp(costume, "B") ? 1 : -1, sd = atoi(player) - 1;
				if (cc < 0 || sd < 0 || sd > 1) {
					continue;
				}
				bdat_row_text(hf, cs, k, 2, d->texture[cc][sd], sizeof d->texture[cc][sd]);
				bdat_row_text(hf, cs, k, 3, d->mesh[cc][sd], sizeof d->mesh[cc][sd]);
			}
			if (!read_gltf_dancer(hf, hp, d, err, sizeof err)) {
				bust_errorf("content: custom dancer %s is left out: %s\n", code, err);
				bdat_free(hf);
				memset(d, 0, sizeof *d);
				continue;
			}
			bdat_free(hf);
		}
		if (no_base && !d->model[0][0]) {
			bust_errorf("content: %s:%d: custom dancer %s is left out: base - needs a model in its file\n", path, bdat_row_line(ro, sec, i), code);
			memset(d, 0, sizeof *d);
			continue;
		}
		if (!no_base) {
			bust_rules_share(next, bi);
		}
		next++;
	}
	bdat_free(ro);
	return true;
}

/* The move tables: moves.bdat (.claude/docs/engine/CONTENT.md). */
/* The engine's move table, for a content root without the disc's (.claude/docs/engine/STAGES.md "Without the disc"): every move id
 * and reaction state plays the clip slot of its name (model/dancer_gltf.h bust_dancer_clip_label, .claude/docs/formats/Animations.md "Clip
 * names"): the command moves 0..28 NEUTRAL, A .. ZZZ and 29..35 FINISH1..7; the solos SOLO_<4|8|16>_<A|B|C>; the states
 * by their names; the falls' two parts. A letter's _alt plays when the dancer repeats the move (the engine's own rule: the
 * original's rows name a preceding move). */
static void moves_default(bust_moves_def *const m)
{
	memset(m, 0xff, sizeof *m);
	static char const *const letters[29] = { "NEUTRAL", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P",
		"Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "ZZ", "ZZZ" };
	char name[24];
	for (int k = 0; k < 29; k++) {
		m->command[k] = (u8)bust_dancer_clip_slot(letters[k]);
	}
	for (int k = 29; k < 36; k++) {
		snprintf(name, sizeof name, "FINISH%d", k - 28); m->command[k] = (u8)bust_dancer_clip_slot(name);
	}
	int rows = 0;
	for (int k = 1; k < 29; k++) {
		if (rows >= 15) {
			break;
		}
		snprintf(name, sizeof name, "%s_alt", letters[k]);
		int const alt = bust_dancer_clip_slot(name);
		if (alt < 0) {
			continue;
		}
		m->alt[rows][0] = m->alt[rows][2] = m->command[k];
		m->alt[rows][1] = m->alt[rows][3] = (u8)alt;
		rows++;
	}
	static char const cls[3] = { 'A', 'B', 'C' };
	static int const bars[3] = { 4, 8, 16 };
	for (int d = 0; d < 3; d++) {
		for (int u = 0; u < 3; u++) {
			snprintf(name, sizeof name, "SOLO_%d_%c", bars[u], cls[d]); m->solo[3 * d + u] = (u8)bust_dancer_clip_slot(name);
		}
	}
	static struct { int id; char const *name; } const states[] = {
		{ 100, "WALK" }, { 105, "INDIVIDUAL" }, { 106, "WAIT" }, { 110, "ATTACK1" }, { 111, "ATTACK2" }, { 120, "HIT1" }, { 121, "HIT2" },
		{ 122, "HIT3" }, { 123, "TIRED" }, { 124, "CAUGHT" }, { 130, "DOWN1" }, { 131, "DOWN1b" }, { 132, "DOWN2" }, { 133, "DOWN2b" },
		{ 134, "DOWN3" }, { 135, "DOWN3b" }, { 140, "WIN1" }, { 141, "WIN2" }, { 142, "WIN3" }, { 150, "LOSE1" }, { 151, "LOSE2" },
		{ 160, "FEVER1" }, { 161, "FEVER2" }, { 170, "DODGE" },
	};
	for (size_t k = 0; k < sizeof states / sizeof states[0]; k++) {
		m->state[states[k].id - 100] = (u8)bust_dancer_clip_slot(states[k].name);
	}
	for (int k = 0; k < 3; k++) {   /* ids 200..202: (id + 0x38) & 0xff = 0..2 */
		snprintf(name, sizeof name, "DOWN%d", k + 1);
		m->pair_a[k] = (u8)bust_dancer_clip_slot(name);
		snprintf(name, sizeof name, "DOWN%db", k + 1);
		m->pair_b[k] = (u8)bust_dancer_clip_slot(name);
	}
	m->present = true;
}

static bool load_moves(bust_script const *s, bust_moves_def *m)
{
	(void)s;
	memset(m, 0, sizeof *m);
	char path[1200], err[300] = "";
	snprintf(path, sizeof path, "%s/moves.bdat", g_shared_dir);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f) {   /* missing: the engine's own table (a content root without the disc's); malformed: an error */
		if (err[0]) {
			bust_errorf("content: %s\n", err); return false;
		}
		moves_default(m);
		bust_warnf("content: no moves.bdat: the engine's move table (each move to the clip slot of its name)\n");
		return true;
	}
	int const sec = bdat_section(f, "moves");
	static struct { char const *key; size_t off; int n; } const keys[] = {
		{ "commands", offsetof(bust_moves_def, command), 36 }, { "solos", offsetof(bust_moves_def, solo), 9 },
		{ "states", offsetof(bust_moves_def, state), 80 }, { "pairs_first", offsetof(bust_moves_def, pair_a), 8 },
		{ "pairs_second", offsetof(bust_moves_def, pair_b), 8 },
	};
	s64 v[80];
	if (sec < 0) {
		bdat_fail(f, 0, err, sizeof err, "a [moves] section is required");
	}
	for (size_t k = 0; sec >= 0 && k < sizeof keys / sizeof keys[0]; k++) {
		if (dancer_ints(f, sec, keys[k].key, v, keys[k].n, true, 0, 255, err, sizeof err) != keys[k].n) {
			char msg[80];
			snprintf(msg, sizeof msg, "%s: %d bytes are required", keys[k].key, keys[k].n);
			bdat_fail(f, bdat_key_line(f, sec, keys[k].key), err, sizeof err, msg);
			break;
		}
		for (int i = 0; i < keys[k].n; i++) {
			((u8 *)m + keys[k].off)[i] = (u8)v[i];
		}
	}
	static s64 rows[15 * 4];
	if (!err[0] && dancer_rows(f, "alternates", rows, 4, 15, err, sizeof err) != 15) {
		bdat_fail(f, 0, err, sizeof err, "[alternates]: 15 rows are required");
	}
	for (int i = 0; !err[0] && i < 15 * 4; i++) {
		if (rows[i] < 0 || rows[i] > 255) {
			bdat_fail(f, bdat_row_line(f, bdat_section(f, "alternates"), i / 4), err, sizeof err, "bytes are required"); break;
		}
		m->alt[i / 4][i % 4] = (u8)rows[i];
	}
	bdat_free(f);
	if (err[0]) {
		bust_errorf("content: %s\n", err); return false;
	}
	m->present = true;
	return true;
}


/* A frontend table's rows of `cols` values into out (cols a row), the text column `tc` (-1: none) into str and 0 in its
 * place: the row count, which must be `need` (-1: any, up to max); -1 with err set. */
static int ui_table(bdat const *f, char const *name, int cols, int const tc, int *const out, char (*str)[BUST_UI_STR], int const max, int const need, char *const err, size_t const es)
{
	int const sec = bdat_section(f, name);
	char msg[96];
	if (sec < 0 || bdat_columns(f, sec) != cols) {
		snprintf(msg, sizeof msg, "the table [%s] of %d columns is required", name, cols);
		bdat_fail(f, 0, err, es, msg);
		return -1;
	}
	int const n = bdat_rows(f, sec);
	if (n > max || (need >= 0 && n != need)) {
		snprintf(msg, sizeof msg, "[%s] has %d rows (%d %s)", name, n, need >= 0 ? need : max, need >= 0 ? "are required" : "at most");
		bdat_fail(f, 0, err, es, msg);
		return -1;
	}
	for (int r = 0; r < n; r++) {
		for (int c = 0; c < cols; c++) {
			s64 v = 0;
			char text[BUST_UI_STR] = "";
			int const kind = bdat_row_value(f, sec, r, c, &v, text, sizeof text);
			if (c == tc ? kind != BDAT_STRING && kind != BDAT_WORD : kind != BDAT_INT) {
				snprintf(msg, sizeof msg, "[%s]: column %d is %s", name, c + 1, c == tc ? "a text" : "an integer");
				bdat_fail(f, bdat_row_line(f, sec, r), err, es, msg);
				return -1;
			}
			out[r * cols + c] = c == tc ? 0 : (int)v;
			if (c == tc) {
				memcpy(str[r], text, BUST_UI_STR);
			}
		}
	}
	return n;
}

/* A key's exactly n integers. */
static bool ui_ints(bdat const *f, int sec, char const *key, int *const out, int const n, char *const err, size_t const es)
{
	s64 v[16];
	if (n > 16 || bdat_ints(f, sec, key, v, 16) != n) {
		char msg[96];
		snprintf(msg, sizeof msg, "%s: %d integers are required", key, n);
		bdat_fail(f, bdat_key_line(f, sec, key), err, es, msg);
		return false;
	}
	for (int i = 0; i < n; i++) {
		out[i] = (int)v[i];
	}
	return true;
}

static void to_prim(int const *v, bust_opt_prim *p)
{
	*p = (bust_opt_prim){ (s16)v[0], (s16)v[1], (s16)v[2], (s16)v[3], (u16)v[4], (u16)v[5], (u16)v[6], (u16)v[7], (u8)v[8], (u8)v[9], (u8)v[10] };
}

static bool ui_states(bdat const *f, char const *name, bust_opt_state *const st, int const n, bust_ui_def const *const u, char *const err, size_t const es)
{
	int v[32 * 4];
	if (ui_table(f, name, 4, -1, v, NULL, n, n, err, es) < 0) {
		return false;
	}
	for (int i = 0; i < n; i++) {
		st[i] = (bust_opt_state){ (u16)v[4 * i], (u16)v[4 * i + 1], (u16)v[4 * i + 2], (u16)v[4 * i + 3] };
		if (st[i].pfirst + st[i].pn > u->opt_prim_count || st[i].tfirst + st[i].tn > u->opt_text_count) {
			char msg[96];
			snprintf(msg, sizeof msg, "[%s]: a state outside the lists", name);
			bdat_fail(f, 0, err, es, msg);
			return false;
		}
	}
	return true;
}

static bool ui_texts(bdat const *f, char const *name, bust_opt_text *const out, int const max, int const need, int *count, char *const err, size_t const es)
{
	/* the read's scratch: the numbers and the texts of the largest table */
	int *const v = bust_alloc((size_t)BUST_OPT_TEXTS * 5 * sizeof *v);
	char (*const ts)[BUST_UI_STR] = bust_alloc((size_t)BUST_OPT_TEXTS * sizeof *ts);
	int const n = v && ts ? ui_table(f, name, 5, 2, v, ts, max, need, err, es) : -1;
	if (n < 0) {
		if (!v || !ts) {
			bdat_fail(f, 0, err, es, "no memory for the texts");
		}
		bust_free(v); bust_free(ts);
		return false;
	}
	for (int i = 0; i < n; i++) {
		bust_opt_text *const x = &out[i];
		x->x = (s16)v[5 * i]; x->y = (s16)v[5 * i + 1];
		memcpy(x->s, ts[i], BUST_UI_STR);
		x->font = (u8)v[5 * i + 3]; x->pal = (u8)v[5 * i + 4];
	}
	bust_free(v); bust_free(ts);
	if (count) {
		*count = n;
	}
	return true;
}

/* The language's frontend.bdat (CONTENT.md "What is generated") into the registry. */
static bool read_ui(bdat const *f, bust_ui_def *const u, int *const v, char *const err, size_t const es)
{
	static char names[BUST_VIEW_MOVES][BUST_UI_STR];
	if (ui_table(f, "fonts", 4, -1, v, NULL, 4, 4, err, es) < 0) {
		return false;
	}
	for (int k = 0; k < 4; k++) {
		u->font_cell[k] = (u8)v[4 * k];
		for (int i = 0; i < 3; i++) {
			u->font_face[k][i] = (s16)v[4 * k + 1 + i];
		}
	}
	if (ui_table(f, "font_glyphs", 4, -1, v, NULL, 4 * BUST_FONT_GLYPHS, 4 * BUST_FONT_GLYPHS, err, es) < 0) {
		return false;
	}
	for (int r = 0; r < 4 * BUST_FONT_GLYPHS; r++) {
		if (v[4 * r] != r / BUST_FONT_GLYPHS) {
			bdat_fail(f, 0, err, es, "[font_glyphs]: the fonts' glyphs in font order are required"); return false;
		}
		for (int i = 0; i < 3; i++) {
			u->font_glyph[r / BUST_FONT_GLYPHS][r % BUST_FONT_GLYPHS][i] = (u8)v[4 * r + 1 + i];
		}
	}
	if (ui_table(f, "credit_glyphs", 4, -1, v, NULL, 96, 96, err, es) < 0) {
		return false;
	}
	for (int c = 0; c < 96 * 4; c++) {
		u->credit_glyph[c / 4][c % 4] = (u8)v[c];
	}
	if (ui_table(f, "credit_emblem_offsets", 2, -1, v, NULL, 45, 45, err, es) < 0) {
		return false;
	}
	for (int c = 0; c < 45 * 2; c++) {
		u->credit_emblem_off[c / 2][c % 2] = (s8)v[c];
	}

	int const view = bdat_section(f, "view"), labels = bdat_section(f, "view_labels");
	if (view < 0 || labels < 0) {
		bdat_fail(f, 0, err, es, "[view] and [view_labels] are required"); return false;
	}
	if (!ui_ints(f, view, "presets", v, 8, err, es)) {
		return false;
	}
	for (int i = 0; i < 8; i++) {
		u->view_preset_base[i] = (u8)v[i];
	}
	if (!ui_ints(f, view, "camera", v, 10, err, es)) {
		return false;
	}
	for (int i = 0; i < 10; i++) {
		u->view_cam_pos[i] = (s16)v[i];
	}
	static char const *const XK[5] = { "x_label", "x_display", "x_cross", "x_onoff", "x_onoff_free" };
	s16 *const xv[5] = { &u->view_x_label, &u->view_x_display, &u->view_x_cross, &u->view_x_onoff, &u->view_x_onoff_free };
	for (int i = 0; i < 5; i++) {
		if (!ui_ints(f, view, XK[i], v, 1, err, es)) {
			return false;
		}
		*xv[i] = (s16)v[0];
	}
	for (int i = 0; i < BUST_VIEW_LABELS; i++) {
		if (!bdat_text(f, labels, bust_view_label_key(i), u->view_label[i], BUST_UI_STR)) {
			bdat_fail(f, 0, err, es, "[view_labels]: a label is missing");
			return false;
		}
	}
	if (ui_table(f, "view_moves", 3, 0, v, names, BUST_VIEW_MOVES, BUST_VIEW_MOVES, err, es) < 0) {
		return false;
	}
	for (int i = 0; i < BUST_VIEW_MOVES; i++) {
		memcpy(u->view_move_name[i], names[i], BUST_UI_STR);
		u->view_move_id[i] = (u8)v[3 * i + 1];
		u->view_move_beats[i] = (u8)v[3 * i + 2];
	}

	int const opt = bdat_section(f, "options");   /* absent when the disc's option screen is not read (ui.opt_available) */
	if (opt < 0) {
		return true;
	}
	u->opt_available = true;
	if (!ui_ints(f, opt, "test_xa", v, 12, err, es)) {
		return false;
	}
	for (int k = 0; k < 12; k++) {
		if (v[k] < 0 || v[k] > 15) {
			bdat_fail(f, bdat_key_line(f, opt, "test_xa"), err, es, "test_xa: a channel is 0..15"); return false;
		}
		u->opt_test_xa[k] = (u8)v[k];
	}
	int const np = ui_table(f, "option_prims", 11, -1, v, NULL, BUST_OPT_PRIMS, -1, err, es);
	if (np < 0) {
		return false;
	}
	/* both tables in blocks of their own counts (ui_table refuses more rows than the limit) */
	int const tsec = bdat_section(f, "option_texts");
	int const texts = tsec < 0 ? 0 : bdat_rows(f, tsec) < BUST_OPT_TEXTS ? bdat_rows(f, tsec) : BUST_OPT_TEXTS;
	u->opt_prims = bust_calloc(np ? (size_t)np : 1, sizeof *u->opt_prims);
	u->opt_texts = bust_calloc(texts ? (size_t)texts : 1, sizeof *u->opt_texts);
	if (!u->opt_prims || !u->opt_texts) {
		bdat_fail(f, 0, err, es, "no memory for the option pages"); return false;
	}
	u->opt_prim_count = np;
	for (int i = 0; i < np; i++) {
		to_prim(&v[11 * i], &u->opt_prims[i]);
	}
	if (!ui_texts(f, "option_texts", u->opt_texts, texts, -1, &u->opt_text_count, err, es)) {
		return false;
	}
	if (!ui_states(f, "option_page0", u->opt_page0, 4, u, err, es) || !ui_states(f, "option_page1", u->opt_page1, 32, u, err, es)
		|| !ui_states(f, "option_page2", u->opt_page2, 18, u, err, es)) {
		return false;
	}
	int const nt = ui_table(f, "option_tests", 12, -1, v, NULL, 24, -1, err, es);
	if (nt < 0) {
		return false;
	}
	for (int i = 0; i < nt; i++) {
		int const t = v[12 * i];
		if (t < 0 || t >= 12 || u->opt_test_count[t] >= 2) {
			bdat_fail(f, 0, err, es, "[option_tests]: 12 tracks of up to two sprites (none: the song title in text)");
			return false;
		}
		to_prim(&v[12 * i + 1], &u->opt_tests[t][u->opt_test_count[t]++]);
	}
	return ui_texts(f, "option_sfx", u->opt_sfx, BUST_OPT_SFX, BUST_OPT_SFX, NULL, err, es);
}

static bool load_ui(bust_ui_def *const u)
{
	memset(u, 0, sizeof *u);
	char path[1200], err[256] = "";
	snprintf(path, sizeof path, "%s/frontend.bdat", g_content_dir);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f && !err[0]) {   /* no language content: the built-in font and the port's own pages */
		bust_errorf("content: no frontend (the language's content is missing: the menus use the built-in font)\n");
		return true;
	}
	/* the tables' numbers are read into a scratch array the largest table fits (1.5 MB), the read's alone */
	int *const v = f ? bust_calloc((size_t)BUST_OPT_PRIMS * 12, sizeof *v) : NULL;
	bool const ok = v && read_ui(f, u, v, err, sizeof err);
	bust_free(v);
	bdat_free(f);
	if (!ok) {
		bust_errorf("content: %s\n", err);
		ui_drop(u);
		memset(u, 0, sizeof *u);
		return false;
	}
	u->present = true;
	return true;
}

static char const *const MODULE_NAMES[BUST_MODULES] = {
	"panorama", "clear_fade", "clear_tier" };

/* The engine's hand-written dancer traits and stage behaviours (.claude/docs/engine/CONTENT.md "Hand-written data"): the files
 * <engine scripts>/data/dancers/<code>.bdat and data/stages/<code>.bdat made into the tables require("character_modules")
 * and require("stage_modules") return: by code, a dancer's [dancer] keys with [effect] as attack_effect and its other sections
 * by name; a stage's [behaviour] and [module] sections as its list, in file order (a module's `name` its first item). */
/* A custom stage's `data` file (relative to the definitions file), or false. */
static bool custom_data_path(lua_State *L, char const *code, char *const out, size_t n)
{
	int const top = lua_gettop(L);
	bool found = false;
	bust_custom_stage_push_defs(L);
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, code);
	} else {
		lua_pushnil(L);
	}
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "data");
		char const *const data = lua_tostring(L, -1);
		if (data && *data) {
			if (data[0] == '/') {
				snprintf(out, n, "%s", data);
			} else {
				snprintf(out, n, "%.590s/%.590s", bust_custom_stage_dir_in(L, code), data);
			}
			found = true;
		}
	}
	lua_settop(L, top);
	return found;
}

static bool install_module_tables(lua_State *L, bust_content const *c)
{
	static char const *const MOD[2] = { "character_modules", "stage_modules" };
	int const top = lua_gettop(L);
	lua_getglobal(L, "package");
	lua_getfield(L, -1, "loaded");
	int const loaded = lua_gettop(L);
	bool ok = true;
	for (int kind = 0; kind < 2; kind++) {
		if (!ok) {
			break;
		}
		lua_newtable(L);
		int const mt = lua_gettop(L);
		int const n = kind ? c->stage_count : BUST_ROSTER_MAX;
		for (int i = 0; i < n; i++) {
			if (!ok) {
				break;
			}
			char const *code = kind ? stage_at(c, i)->code : dancer_at(c, i)->code;
			if (!code[0]) {
				continue;
			}
			char path[1200], low[16], err[300] = "";
			/* a custom dancer's traits are its base's file, then its own over it (the name and the locks are its own alone) */
			char const *const base = !kind && dancer_at(c, i)->base[0] ? dancer_at(c, i)->base : NULL;
			bdat *bf = NULL;
			char rel[64];
			if (base) {
				lower(base, low, sizeof low);
				snprintf(rel, sizeof rel, "data/dancers/%s.bdat", low);
				bust_engine_file(rel, path, sizeof path);
				bf = bdat_load(path, err, sizeof err);
				if (!bf && err[0]) {
					bust_errorf("content: %s\n", err); err[0] = 0;
				}
			}
			lower(code, low, sizeof low);
			snprintf(rel, sizeof rel, "data/%s/%s.bdat", kind ? "stages" : "dancers", low);
			bust_engine_file(rel, path, sizeof path);
			bdat *f = bdat_load(path, err, sizeof err);
			if (!f && err[0]) {
				bust_errorf("content: %s\n", err); ok = false; bdat_free(bf); continue;
			}
			/* a custom stage's `data` (script/custom_stage.h) with [module] / [behaviour] sections: its list in place of the
			 * stage's (a new slot has no list of its own otherwise) */
			if (kind && custom_data_path(L, code, path, sizeof path)) {
				bdat *const cf = bdat_load(path, err, sizeof err);
				bool has = false;
				int const nsec = cf ? bdat_sections(cf) : 0;
				for (int sec = 0; sec < nsec; sec++) {
					if (has) {
						break;
					}
					char name[64];
					bdat_section_name(cf, sec, name, sizeof name);
					has = !strcmp(name, "module") || !strcmp(name, "behaviour");
				}
				if (has) {
					bdat_free(f); f = cf;
				} else {
					bdat_free(cf);
				}
				err[0] = 0;
			}
			if (!f && !bf) {
				continue;
			}
			lua_newtable(L);
			int const et = lua_gettop(L);
			int items = 0;
			for (int layer = 0; layer < 2; layer++) {
				if (!ok) {
					break;
				}
				bdat const *const lf = layer ? f : bf;
				if (!lf) {
					continue;
				}
				for (int sec = 0; sec < bdat_sections(lf); sec++) {
					if (!ok) {
						break;
					}
					char name[64];
					bdat_section_name(lf, sec, name, sizeof name);
					if (!kind) {
						if (!strcmp(name, "dancer")) {
							ok = bdat_set_section(L, et, lf, sec, err, sizeof err);
						} else if ((ok = bdat_push_section(L, lf, sec, err, sizeof err))) {
							lua_setfield(L, et, !strcmp(name, "effect") ? "attack_effect" : name);
						}
					} else if (!strcmp(name, "behaviour") || !strcmp(name, "module")) {
						if (!(ok = bdat_push_section(L, lf, sec, err, sizeof err))) {
							break;
						}
						if (name[0] == 'm') {
							if (lua_getfield(L, -1, "name") != LUA_TSTRING) {
								bdat_fail(lf, 0, err, sizeof err, "[module] without its name"); ok = false; lua_pop(L, 2); break;
							}
							lua_rawseti(L, -2, 1);
							lua_pushnil(L);
							lua_setfield(L, -2, "name");
						}
						lua_rawseti(L, et, ++items);
					}
				}
				if (!layer && base) {
					static char const *const own[] = { "name", "select_name", "author", "needs_unlock", "needs_clear", "sets_unlock", "stage", "rules", "scale", "costumes",
						"model", "model_b", "unit", "skinning", "clips" };
					for (size_t k = 0; k < sizeof own / sizeof own[0]; k++) {
						lua_pushnil(L); lua_setfield(L, et, own[k]);
					}
					/* a glTF body: the base's traits on the disc body's nodes are not its */
					static char const *const nodes[] = { "dangle", "spin", "palette_swap", "companion", "props", "couple" };
					for (size_t k = 0; dancer_at(c, i)->model[0][0] && k < sizeof nodes / sizeof nodes[0]; k++) {
						lua_pushnil(L); lua_setfield(L, et, nodes[k]);
					}
					lua_getfield(L, et, "mirror_as");
					if (lua_isnil(L, -1)) {
						lua_pushstring(L, base); lua_setfield(L, et, "mirror_as");
					}
					lua_pop(L, 1);
				}
			}
			bdat_free(bf);
			if (!ok) {
				bust_errorf("content: %s\n", err);
			}
			bdat_free(f);
			lua_setfield(L, mt, code);
		}
		lua_setfield(L, loaded, MOD[kind]);
	}
	lua_settop(L, top);
	return ok;
}

/* The stage behaviours (install_module_tables' stage_modules): the scripted ones by entry, the C modules and their
 * parameters. */
static bust_assets *g_load_assets;   /* the disc during bust_content_ensure: the modules' disc descriptors read from it */

static bool load_modules(bust_script *s, bust_content *c)
{
	lua_State *L = bust_script_state(s);
	int const top = lua_gettop(L);
	if (!bust_script_require(s, "stage_modules")) {
		return false;
	}
	reader r = { L, "stage_modules", true };
	int const mt = lua_gettop(L);
	for (int i = 0; i < c->stage_count; i++) {
		if (!r.ok) {
			/* the stage before: its behaviours do not resolve (a parameter read from an overlay the disc lacks): they are
			 * left out, the stage stays (it will not load without its file anyway); the load goes on */
			bust_stage_def *const bad = stage_new(c, i - 1);
			bust_errorf("content: stage %s: its behaviours are left out\n", bad->code);
			bad->modules = 0; bad->param_count = 0; bad->script_count = 0;
			r.ok = true;
		}
		/* the stage's archive, if a parameter reads from it, stays open over the stage's entries */
		int const held = g_load_assets ? bust_assets_mark(g_load_assets) : 0;
		bust_disc_params_hold(true);
		lua_getfield(L, mt, stage_new(c, i)->code);
		if (lua_istable(L, -1)) {
			snprintf(r.where, sizeof r.where, "stage_modules.%s", stage_new(c, i)->code);
			lua_Integer n = luaL_len(L, -1);
			for (lua_Integer k = 1; k <= n && r.ok; k++) {
				lua_rawgeti(L, -1, k);
				int e = lua_gettop(L);
				bool const tab = lua_istable(L, e);
				if (tab) {
					lua_getfield(L, e, "script");
					bool const scripted = lua_isstring(L, -1);
					if (scripted && stage_new(c, i)->script_count < 8) {
						bust_stage_def *const sd = stage_new(c, i);
						snprintf(sd->scripts[sd->script_count], sizeof sd->scripts[0], "%s", lua_tostring(L, -1));
						sd->script_entry[sd->script_count++] = (int)k;
					}
					lua_pop(L, 1);
					if (scripted) {
						lua_settop(L, e - 1); continue;
					}
				}
				if (tab) {
					lua_rawgeti(L, e, 1);
				}
				char const *name = lua_tostring(L, -1);
				int m = 0;
				while (m < BUST_MODULES && (!name || strcmp(name, MODULE_NAMES[m]))) {
					m++;
				}
				if (m == BUST_MODULES) {
					fail(&r, name ? name : "?", "an unknown module");
				} else {
					stage_new(c, i)->modules |= 1u << (unsigned)m;
				}
				if (tab && r.ok) {
					/* { "name", key = n or { n, ... } }: the module's parameters */
					lua_pushnil(L);
					while (lua_next(L, e)) {
						bust_stage_def *const sd = stage_new(c, i);
						if (lua_type(L, -2) == LUA_TSTRING) {
							if (sd->param_count >= BUST_CONTENT_MODULE_PARAMS) {
								fail(&r, name, "too many parameters"); lua_pop(L, 2); break;
							}
							bust_module_param *pp = &sd->param[sd->param_count];
							memset(pp, 0, sizeof *pp);
							pp->module = (u8)m;
							snprintf(pp->key, sizeof pp->key, "%s", lua_tostring(L, -2));
							bust_disc_params_push(L, -1, g_load_assets, stage_new(c, i)->code, stage_new(c, i)->base,
								stage_new(c, i)->base >= 0 && stage_new(c, i)->base < c->stage_count ? &stage_new(c, stage_new(c, i)->base)->disc : NULL);   /* disc_params.h descriptors */
							lua_replace(L, -2);
							if (lua_isinteger(L, -1)) {
								pp->v[0] = (s32)lua_tointeger(L, -1); pp->n = 1;
							} else if (lua_isboolean(L, -1)) {
								pp->v[0] = lua_toboolean(L, -1); pp->n = 1;
							} else if (lua_istable(L, -1)) {
								lua_Integer const vn = luaL_len(L, -1);
								for (lua_Integer j = 1; j <= vn && j <= 12; j++) {
									lua_rawgeti(L, -1, j);
									pp->v[j - 1] = (s32)lua_tointeger(L, -1);
									lua_pop(L, 1);
								}
								pp->n = (u8)(vn < 12 ? vn : 12);
								if (vn > 12) {
									fail(&r, pp->key, "at most 12 values");
								}
							} else {
								fail(&r, pp->key, "an integer, a boolean or a list of integers is required");
							}
							sd->param_count++;
						}
						lua_pop(L, 1);
					}
				}
				lua_settop(L, e - 1);
			}
		}
		lua_pop(L, 1);
		bust_disc_params_hold(false);
		if (g_load_assets) {
			bust_assets_release_since(g_load_assets, held);
		}
	}
	lua_settop(L, top);
	return r.ok;
}

/* The dancers' traits (install_module_tables' character_modules): a table by dancer code. */
static bool load_character_modules(bust_script *s, bust_content *const c)
{
	lua_State *L = bust_script_state(s);
	int const top = lua_gettop(L);
	if (!bust_script_require(s, "character_modules")) {
		return false;
	}
	reader r = { L, "character_modules", true };
	int const mt = lua_gettop(L);
	for (int i = 0; i < BUST_ROSTER_MAX && r.ok; i++) {
		bust_char_def *d = dancer_at(c, i);
		if (!d->code[0]) {
			continue;
		}
		lua_getfield(L, mt, d->code);
		int ct = lua_gettop(L);
		if (lua_istable(L, ct)) {
			lua_getfield(L, ct, "dangle");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.dangle", d->code);
				static int pv[18];
				int np = 0;
				get_rows(&r, t, "pieces", pv, 3, 6, &np);
				for (int k = 0; k < np; k++) {
					d->dangle.piece[k].node = pv[3 * k]; d->dangle.piece[k].plane = pv[3 * k + 1]; d->dangle.piece[k].div = pv[3 * k + 2] ? pv[3 * k + 2] : 1;
				}
				lua_getfield(L, t, "floor"); char const *const fl = lua_tostring(L, -1); d->dangle.floor_first = fl && !strcmp(fl, "first"); lua_pop(L, 1);
				lua_getfield(L, t, "wind"); d->dangle.wind = lua_toboolean(L, -1); lua_pop(L, 1);
				char kind[16] = "pendulum";
				lua_getfield(L, t, "kind");
				if (lua_isstring(L, -1)) {
					snprintf(kind, sizeof kind, "%s", lua_tostring(L, -1));
				}
				lua_pop(L, 1);
				d->dangle.kind = !strcmp(kind, "pendulum") ? BUST_DANGLE_PENDULUM : !strcmp(kind, "tail") ? BUST_DANGLE_TAIL : !strcmp(kind, "spring") ? BUST_DANGLE_SPRING : 0;
				if (!d->dangle.kind) {
					fail(&r, "kind", "\"pendulum\", \"tail\" or \"spring\" is required");
				}
				lua_getfield(L, t, "tip"); d->dangle.tip = lua_isinteger(L, -1) ? (s32)lua_tointeger(L, -1) : 0x1889; lua_pop(L, 1);
				lua_getfield(L, t, "chain"); d->dangle.chain = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : 4; lua_pop(L, 1);
				lua_getfield(L, t, "ref"); d->dangle.ref = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : 0; lua_pop(L, 1);
				lua_getfield(L, t, "wind_push"); d->dangle.wind_push = lua_isinteger(L, -1) ? (s32)lua_tointeger(L, -1) : 0x3c; lua_pop(L, 1);
				lua_getfield(L, t, "wind_shift"); d->dangle.wind_shift = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : 8; lua_pop(L, 1);
				d->dangle.count = r.ok ? np : 0;
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "spin");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				lua_Integer n = luaL_len(L, t);
				snprintf(r.where, sizeof r.where, "character_modules.%s.spin", d->code);
				for (lua_Integer k = 1; k <= n && k <= 2 && r.ok; k++) {
					lua_rawgeti(L, t, k);
					int e = lua_gettop(L);
					if (!lua_istable(L, e)) {
						fail(&r, "spin", "tables are required");
					} else {
						d->spin.node[k - 1].on = (u32)get_int(&r, e, "on");
						d->spin.node[k - 1].off = (u32)get_int(&r, e, "off");
						d->spin.node[k - 1].node = (int)get_int(&r, e, "node");
						d->spin.node[k - 1].rate = (s32)get_int(&r, e, "rate");
						d->spin.count = (int)k;
					}
					lua_settop(L, e - 1);
				}
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "palette_swap");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				lua_Integer n = luaL_len(L, t);
				snprintf(r.where, sizeof r.where, "character_modules.%s.palette_swap", d->code);
				for (lua_Integer k = 1; k <= n && k <= 8; k++) {
					lua_rawgeti(L, t, k);
					int e = lua_gettop(L);
					if (!lua_istable(L, e)) {
						fail(&r, "palette_swap", "tables are required");
					} else {
						d->palette_swap.row[k - 1].cmd = (u32)get_int(&r, e, "cmd");
						d->palette_swap.row[k - 1].source = (u8)get_int(&r, e, "source");
						d->palette_swap.row[k - 1].target = (u8)get_int(&r, e, "target");
						d->palette_swap.count = (int)k;
					}
					lua_settop(L, e - 1);
				}
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "clip_start");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				for (lua_Integer k = 1; k <= luaL_len(L, t) && k <= 4; k++) {
					lua_rawgeti(L, t, k);
					if (lua_isinteger(L, -1)) {
						d->clip_start[d->clip_start_count++] = (u32)lua_tointeger(L, -1);
					}
					lua_pop(L, 1);
				}
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "camera_shake");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.camera_shake", d->code);
				d->camera_shake.cmd = (u32)get_int(&r, t, "cmd");
				d->camera_shake.amount = (s32)get_int(&r, t, "amount");
				d->camera_shake.on = r.ok;
			}
			lua_pop(L, 1);
			snprintf(r.where, sizeof r.where, "character_modules.%s", d->code);
			lua_getfield(L, ct, "stand");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				d->stand.x = (s32)bust_lua_int_field(L, t, "x", 0x310);
				d->stand.y = (s32)bust_lua_int_field(L, t, "y", 0);
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "couple");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.couple", d->code);
				d->couple.marker_x = (s32)get_int(&r, t, "marker_x");
				d->couple.dance_view_x = (s32)get_int(&r, t, "dance_view_x");
				d->couple.partner_x = (s32)get_int(&r, t, "partner_x");
				d->couple.pair_shift = (s32)get_int(&r, t, "pair_shift");
				d->couple.on = r.ok;
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "special");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.special", d->code);
				d->special.ready_anim = (int)get_int(&r, t, "ready_anim");
				d->special.ready_clip = (int)get_int(&r, t, "ready_clip");
				d->special.raise = (s32)get_int(&r, t, "raise");
				d->special.on = r.ok;
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "result_shot");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.result_shot", d->code);
				char sw[8] = "";
				d->result_shot.clip = (int)get_int(&r, t, "clip");
				get_str(&r, t, "swap", sw, sizeof sw);
				d->result_shot.swap = !strcmp(sw, "none") ? 0 : !strcmp(sw, "far") ? 1 : !strcmp(sw, "both") ? 2 : -1;
				if (d->result_shot.swap < 0) {
					fail(&r, "swap", "\"none\", \"far\" or \"both\" is required");
				}
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "stage");
			if (lua_isstring(L, -1)) {
				snprintf(d->stage, sizeof d->stage, "%s", lua_tostring(L, -1));
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "rules");
			if (lua_isstring(L, -1)) {
				snprintf(d->rules, sizeof d->rules, "%s", lua_tostring(L, -1));
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "select_name");
			if (lua_isstring(L, -1)) {
				snprintf(d->select_name, sizeof d->select_name, "%s", lua_tostring(L, -1));
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "author");
			if (lua_isstring(L, -1)) {
				snprintf(d->author, sizeof d->author, "%s", lua_tostring(L, -1));
			} else {   /* the mod its file comes from */
				char rel[64];
				snprintf(rel, sizeof rel, "data/dancers/%s.bdat", d->code);
				for (char *q = rel + 13; *q; q++) {
					if (*q >= 'A' && *q <= 'Z') {
						*q += 'a' - 'A';
					}
				}
				snprintf(d->author, sizeof d->author, "%.47s", bust_modfiles_author_of(rel));
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "name");
			if (lua_isstring(L, -1)) {
				snprintf(d->name, sizeof d->name, "%s", lua_tostring(L, -1));
			}
			lua_pop(L, 1);
			d->sets_unlock = (int)bust_lua_int_field(L, ct, "sets_unlock", -1);
			lua_getfield(L, ct, "attack_effect");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.attack_effect", d->code);
				lua_getfield(L, t, "script");
				if (lua_isstring(L, -1)) {
					snprintf(d->attack_effect.script, sizeof d->attack_effect.script, "%s", lua_tostring(L, -1));
				} else {
					fail(&r, "script", "the effect's module name is required");
				}
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "target");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.target", d->code);
				lua_getfield(L, t, "beam_ground"); d->target.beam_ground = lua_toboolean(L, -1); lua_pop(L, 1);
				lua_getfield(L, t, "squash_companion"); d->target.squash_companion = lua_toboolean(L, -1); lua_pop(L, 1);
				d->target.prop_scale_add = (s32)bust_lua_int_field(L, t, "prop_scale_add", 0);
				d->target.squash_floor = (s32)bust_lua_int_field(L, t, "squash_floor", 0);
				int v[3] = { 0, 0, 0 };
				lua_getfield(L, t, "head_offset"); bool ho = lua_istable(L, -1); lua_pop(L, 1);
				if (ho && get_ints(&r, t, "head_offset", v, 3) == 3) {
					for (int k = 0; k < 3; k++) {
						d->target.head_offset[k] = v[k];
					}
				}
			}
			lua_pop(L, 1);
			d->needs_unlock = (int)bust_lua_int_field(L, ct, "needs_unlock", -1);
			d->needs_clear = (int)bust_lua_int_field(L, ct, "needs_clear", -1);
			lua_getfield(L, ct, "cue_dview_off");
			bool const has_off = lua_istable(L, -1);
			lua_pop(L, 1);
			if (has_off) {
				int v[4];
				d->cue_dview_off_count = get_ints(&r, ct, "cue_dview_off", v, 4);
				for (int k = 0; k < d->cue_dview_off_count; k++) {
					d->cue_dview_off[k] = (u16)v[k];
				}
			}
			d->signature_row = (int)bust_lua_int_field(L, ct, "signature_row", -1);
			d->aim_plus_scale = (int)bust_lua_int_field(L, ct, "aim_plus_scale", 0);
			d->steal_clip = (int)bust_lua_int_field(L, ct, "steal_clip", -1);
			lua_getfield(L, ct, "ending");
			if (lua_isstring(L, -1)) {
				snprintf(d->ending, sizeof d->ending, "%s", lua_tostring(L, -1));
			}
			lua_pop(L, 1);
			d->announce_p2 = (int)bust_lua_int_field(L, ct, "announce_p2", 1) & 1;
			lua_getfield(L, ct, "loading_name_x");
			bool const has_lx = lua_istable(L, -1);
			lua_pop(L, 1);
			if (has_lx) {
				int v[2];
				snprintf(r.where, sizeof r.where, "character_modules.%s", d->code);
				if (get_ints(&r, ct, "loading_name_x", v, 2) == 2) {
					d->loading_name_x[0] = v[0]; d->loading_name_x[1] = v[1];
				} else {
					fail(&r, "loading_name_x", "player 1's and player 2's centres are required");
				}
			}
			lua_getfield(L, ct, "mirror_as");
			if (lua_isstring(L, -1)) {
				snprintf(d->mirror_as, sizeof d->mirror_as, "%s", lua_tostring(L, -1));
			}
			lua_pop(L, 1);
			lua_getfield(L, ct, "special_voice");
			bool const has_voice = lua_istable(L, -1);
			lua_pop(L, 1);
			if (has_voice) {
				int v[2];
				snprintf(r.where, sizeof r.where, "character_modules.%s", d->code);
				if (get_ints(&r, ct, "special_voice", v, 2) == 2 && v[1] > 0) {
					d->special_voice.first = (u16)v[0]; d->special_voice.count = v[1];
				} else {
					fail(&r, "special_voice", "the first cue and the count are required");
				}
			}
			lua_getfield(L, ct, "props"); d->props = lua_toboolean(L, -1); lua_pop(L, 1);
			lua_getfield(L, ct, "companion");
			if (lua_istable(L, -1)) {
				int t = lua_gettop(L);
				snprintf(r.where, sizeof r.where, "character_modules.%s.companion", d->code);
				char mode[16];
				get_str(&r, t, "rig", d->companion.rig, sizeof d->companion.rig);
				get_str(&r, t, "mode", mode, sizeof mode);
				d->companion.mode = !strcmp(mode, "follow") ? BUST_COMPANION_FOLLOW : !strcmp(mode, "mirror") ? BUST_COMPANION_MIRROR : 0;
				if (!d->companion.mode) {
					fail(&r, "mode", "\"follow\" or \"mirror\" is required");
				}
				d->companion.entry = (int)get_int(&r, t, "entry");
				lua_getfield(L, t, "home");
				bool const has_home = lua_istable(L, -1);
				lua_pop(L, 1);
				if (has_home) {
					int h[2] = { 0, 0 };
					if (get_ints(&r, t, "home", h, 2) == 2) {
						d->companion.home[0] = h[0]; d->companion.home[1] = h[1];
					}
				}
				lua_getfield(L, t, "offset"); d->companion.offset = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
				lua_getfield(L, t, "pair_clip"); d->companion.pair_clip = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : -1; lua_pop(L, 1);
				lua_getfield(L, t, "pair_turn"); d->companion.pair_turn = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
				lua_getfield(L, t, "release");
				if (lua_istable(L, -1)) {
					int rt = lua_gettop(L);
					d->companion.carried = true;
					d->companion.release_cmd = (u32)get_int(&r, rt, "cmd");
					d->companion.release_rig = (u32)get_int(&r, rt, "rig");
					d->companion.release_combo = (int)get_int(&r, rt, "combo");
					d->companion.release_node = (int)get_int(&r, rt, "node");
					d->companion.release_cue = (int)get_int(&r, rt, "cue");
					d->companion.slide_lift = (s32)get_int(&r, rt, "lift");
					d->companion.slide_x = (s32)get_int(&r, rt, "slide_x");
				}
				lua_pop(L, 1);
				d->companion.on = r.ok;
			}
			lua_pop(L, 1);
		}
		lua_settop(L, ct - 1);
	}
	lua_settop(L, top);
	return r.ok;
}

/* A stage's data in layers (.claude/docs/engine/CONTENT.md): the generated stages/<code>.bdat, then the engine's override
 * (<engine scripts>/data/stages/<code>.bdat), then a custom stage's own (its definition's `data`). A key of a key = values
 * section comes from the highest layer that has it; a table and a repeated section ([retarget], [cycler]) from the highest
 * layer that has any. */
typedef struct {
	bdat *f[3];
	int n;
	char err[300];
} layers;

static int lay_find(layers const *L, char const *const sec, char const *const key, int *s)
{
	for (int i = L->n - 1; i >= 0; i--) {
		int k = bdat_section(L->f[i], sec);
		if (k >= 0 && (!key || bdat_has(L->f[i], k, key))) {
			*s = k; return i;
		}
	}
	return -1;
}

static bool lay_has(layers const *L, char const *sec) { int s; return lay_find(L, sec, NULL, &s) >= 0; }

/* sec.key's integers: exactly n (or up to n when !exact), each lo .. hi; the count, 0 when absent, -1 on an error */
static int lay_ints(layers *L, char const *sec, char const *const key, s64 *const out, int n, bool const exact, s64 const lo, s64 const hi)
{
	int s, i = lay_find(L, sec, key, &s);
	if (i < 0) {
		return 0;
	}
	return dancer_ints(L->f[i], s, key, out, n, exact, lo, hi, L->err, sizeof L->err) ;
}

static bool lay_need(layers *L, char const *sec, char const *const key, s64 *const out, int n, s64 const lo, s64 const hi)
{
	if (lay_ints(L, sec, key, out, n, true, lo, hi) == n) {
		return true;
	}
	char msg[120];
	snprintf(msg, sizeof msg, "[%s] %s: %d values are required", sec, key, n);
	bdat_fail(L->f[0], 0, L->err, sizeof L->err, msg);
	return false;
}

static bool lay_text(layers const *L, char const *sec, char const *const key, char *const out, size_t n)
{
	int s, i = lay_find(L, sec, key, &s);
	return i >= 0 && bdat_text(L->f[i], s, key, out, n);
}

/* a table section's file and index (the highest layer's), or -1 */
static int lay_table(layers const *L, char const *sec, bdat const **f)
{
	int s, i = lay_find(L, sec, NULL, &s);
	if (i < 0) {
		return -1;
	}
	*f = L->f[i];
	return s;
}

/* An authored chart's sections (.claude/docs/engine/CHARTS.md): the table [sections: turn beats name] (`table`), its first row the
 * free lead-in (the header's packed parameter), the others the stream's codes; a turn is free / p1 / p2 (or 0 / 1 / 2), a
 * name a word or - for none. Returns the beats they span, 0 without the table, -1 on an error. */
static int lay_chart_sections(layers *L, char const *table, bust_chart_def *const c)
{
	bdat const *f = NULL;
	int const s = lay_table(L, table, &f);
	if (s < 0) {
		return 0;
	}
	int const rows = bdat_rows(f, s);
	char msg[160];
	if (rows < 1 || rows > BUST_CONTENT_CHART_CODES + 1) {
		snprintf(msg, sizeof msg, "[%s]: 1 .. %d rows are required", table, BUST_CONTENT_CHART_CODES + 1);
		bdat_fail(f, 0, L->err, sizeof L->err, msg);
		return -1;
	}
	int total = 0;
	c->code_count = 0;
	for (int r = 0; r < rows; r++) {
		char word[32] = "";
		s64 turn = -1, beats = 0;
		int const kind = bdat_row_value(f, s, r, 0, &turn, word, sizeof word);
		if (kind == BDAT_WORD) {
			turn = !strcmp(word, "free") ? 0 : !strcmp(word, "p1") ? 1 : !strcmp(word, "p2") ? 2 : -1;
		} else if (kind != BDAT_INT) {
			turn = -1;
		}
		if (turn < 0 || turn > 2 || bdat_row_value(f, s, r, 1, &beats, word, sizeof word) != BDAT_INT || beats < 1 || beats > 255) {
			snprintf(msg, sizeof msg, "[%s]: a row is a turn (free, p1, p2), 1 .. 255 beats and a name (or -)", table);
			bdat_fail(f, bdat_row_line(f, s, r), L->err, sizeof L->err, msg);
			return -1;
		}
		if (r == 0 && turn != 0) {
			snprintf(msg, sizeof msg, "[%s]: the first row is the free lead-in", table);
			bdat_fail(f, bdat_row_line(f, s, r), L->err, sizeof L->err, msg);
			return -1;
		}
		char name[BUST_CHART_SECTION_NAME] = "";
		if (!bdat_row_text(f, s, r, 2, name, sizeof name) || !strcmp(name, "-")) {
			name[0] = 0;
		}
		snprintf(c->names[r], sizeof c->names[r], "%s", name);
		if (r == 0) {
			c->packed = (int)beats;   /* the countdown starts at packed + 1: the first code is read on beat `beats` */
		} else {
			c->codes[c->code_count++] = (u16)(turn << 8 | beats);
		}
		total += (int)beats;
	}
	return total;
}

/* A chart from its section: the original's header (start_tick, total_ticks, beats, packed, codes), or an authored one
 * (.claude/docs/engine/CHARTS.md): `bpm` and `first_beat` (the song's second of beat 0) in place of the ticks, at the edition's tick
 * rate, and the table `sections` in place of packed and codes (then `beats` defaults to the sections' sum). */
static void lay_chart(layers *L, char const *sec, char const *const sections, bust_chart_def *const c)
{
	memset(c, 0, sizeof *c);
	if (!lay_has(L, sec)) {
		char m[64]; snprintf(m, sizeof m, "a [%s] section is required", sec); bdat_fail(L->f[0], 0, L->err, sizeof L->err, m); return;
	}
	s64 v[BUST_CONTENT_CHART_CODES];
	int const span = lay_chart_sections(L, sections, c);
	if (span < 0) {
		return;
	}
	if (span && !lay_ints(L, sec, "beats", v, 1, true, 1, 0x7fff)) {
		c->beats = span;
	} else {
		if (!lay_need(L, sec, "beats", v, 1, 1, 0x7fff)) {
			return;
		}
		c->beats = (int)v[0];
	}
	char bpm[32] = "", first[32] = "";
	if (lay_text(L, sec, "bpm", bpm, sizeof bpm)) {
		char *e1 = NULL, *e2 = NULL;
		f64 const tempo = strtod(bpm, &e1), hz = bust_region_vblank_hz();
		f64 const t0 = lay_text(L, sec, "first_beat", first, sizeof first) ? strtod(first, &e2) : 5.0;
		if (!e1 || *e1 || (e2 && *e2) || !(tempo >= 20.0 && tempo <= 400.0) || !(t0 >= 0.0 && t0 <= 600.0)) {
			char m[96];
			snprintf(m, sizeof m, "[%s] bpm 20 .. 400 and first_beat 0 .. 600 seconds are required", sec);
			bdat_fail(L->f[0], 0, L->err, sizeof L->err, m);
			return;
		}
		c->start_tick = (int)(t0 * hz + 0.5);
		c->total_ticks = (int)((f64)c->beats * 60.0 / tempo * hz + 0.5);
	} else {
		if (!lay_need(L, sec, "start_tick", v, 1, -0x80000000LL, 0x7fffffff)) {
			return;
		}
		c->start_tick = (int)v[0];
		if (!lay_need(L, sec, "total_ticks", v, 1, -0x80000000LL, 0x7fffffff)) {
			return;
		}
		c->total_ticks = (int)v[0];
	}
	if (span) {
		return;
	}
	if (!lay_need(L, sec, "packed", v, 1, -0x80000000LL, 0x7fffffff)) {
		return;
	}
	c->packed = (int)v[0];
	int n = lay_ints(L, sec, "codes", v, BUST_CONTENT_CHART_CODES, false, 0, 0xfffe);
	if (n > 0) {
		c->code_count = n;
		for (int k = 0; k < n; k++) {
			c->codes[k] = (u16)v[k];
		}
	}
}

static void lay_floor(layers *L, bust_floor_def *const d)
{
	bust_free(d->uv);
	memset(d, 0, sizeof *d);
	if (!lay_has(L, "floor")) {
		return;
	}
	s64 v[3];
	static char const *const keys[6] = { "x0", "z0", "step", "cols", "rows", "tim" };
	s64 kv[6];
	for (int k = 0; k < 6; k++) {
		if (!lay_need(L, "floor", keys[k], v, 1, -32768, 32767)) {
			return;
		}
		kv[k] = v[0];
	}
	if (kv[3] < 1 || kv[4] < 1 || kv[3] * kv[4] > BUST_CONTENT_FLOOR_TILES) {
		bdat_fail(L->f[0], 0, L->err, sizeof L->err, "[floor] cols x rows out of range"); return;
	}
	d->x0 = (s16)kv[0]; d->z0 = (s16)kv[1]; d->step = (s16)kv[2]; d->cols = (u8)kv[3]; d->rows = (u8)kv[4]; d->tim = (s8)kv[5];
	char colour[8] = "";
	lay_text(L, "floor", "colour", colour, sizeof colour);
	if (strcmp(colour, "rgb") && strcmp(colour, "ncds")) {
		bdat_fail(L->f[0], 0, L->err, sizeof L->err, "[floor] colour: rgb or ncds"); return;
	}
	d->colour = !strcmp(colour, "ncds");
	if (!lay_need(L, "floor", "rgb", v, 3, 0, 255)) {
		return;
	}
	for (int k = 0; k < 3; k++) {
		d->rgb[k] = (u8)v[k];
	}
	if (lay_ints(L, "floor", "normal", v, 3, true, -32768, 32767) == 3) {
		for (int k = 0; k < 3; k++) {
			d->normal[k] = (s16)v[k];
		}
	}
	s64 ea = 0;
	if (lay_ints(L, "floor", "eye_above", &ea, 1, true, 0, 1) == 1) {
		d->eye_above = ea != 0;
	}
	bdat const *f = NULL;
	int ts = lay_table(L, "floor_tiles", &f);
	int const n = d->cols * d->rows;
	int const cols = ts >= 0 ? bdat_columns(f, ts) : 0;   /* 9, or 10 with each tile's bin word */
	if (ts < 0 || bdat_rows(f, ts) != n || (cols != 9 && cols != 10)) {
		bdat_fail(f ? f : L->f[0], 0, L->err, sizeof L->err, "[floor_tiles]: one row of 9 or 10 per tile"); return;
	}
	if (!bust_floor_def_tiles(d, n)) {
		bdat_fail(L->f[0], 0, L->err, sizeof L->err, "[floor]: no memory for the tiles"); return;
	}
	for (int t = 0; t < n; t++) {
		s64 r[10] = { 0 };
		if (bdat_row_ints(f, ts, t, r, cols) != cols) {
			bdat_fail(f, bdat_row_line(f, ts, t), L->err, sizeof L->err, "9 or 10 bytes are required"); return;
		}
		for (int k = 0; k < cols; k++) {
			if (r[k] < 0 || r[k] > 255) {
				bdat_fail(f, bdat_row_line(f, ts, t), L->err, sizeof L->err, "bytes are required"); return;
			}
		}
		for (int k = 0; k < 8; k++) {
			d->uv[8 * t + k] = (u8)r[k];
		}
		d->clut_rows[t] = (u8)r[8];
		d->bins[t] = (u8)r[9];
	}
	d->present = true;
}

static void lay_lights(layers *const L, char const *sec, bust_lights_def *const d)
{
	if (!lay_has(L, sec)) {
		return;
	}
	memset(d, 0, sizeof *d);
	s64 v[9];
	char k[32];
	for (int i = 0; i < 3; i++) {
		bust_light_def *const l = &d->light[i];
		snprintf(k, sizeof k, "%s_lcm", bust_light_key_name(i));
		if (!lay_need(L, sec, k, v, 9, -32768, 32767)) {
			return;
		}
		for (int q = 0; q < 9; q++) {
			l->lcm[q] = (s16)v[q];
		}
		snprintf(k, sizeof k, "%s_bk", bust_light_key_name(i));
		if (!lay_need(L, sec, k, v, 3, 0, 255)) {
			return;
		}
		for (int q = 0; q < 3; q++) {
			l->bk[q] = (u8)v[q];
		}
		snprintf(k, sizeof k, "%s_dir", bust_light_key_name(i));
		l->has_dir = lay_ints(L, sec, k, v, 9, true, -32768, 32767) == 9;   /* a direction, when given, wins over e0 / e2 */
		if (l->has_dir) {
			for (int q = 0; q < 9; q++) {
				l->dir[q] = (s16)v[q];
			}
		} else {
			snprintf(k, sizeof k, "%s_e0", bust_light_key_name(i));
			if (!lay_need(L, sec, k, v, 3, -32768, 32767)) {
				return;
			}
			for (int q = 0; q < 3; q++) {
				l->e0[q] = (s16)v[q];
			}
			snprintf(k, sizeof k, "%s_e2", bust_light_key_name(i));
			if (!lay_need(L, sec, k, v, 3, -32768, 32767)) {
				return;
			}
			for (int q = 0; q < 3; q++) {
				l->e2[q] = (s16)v[q];
			}
		}
	}
	d->present = !L->err[0];
}

/* the highest layer with a section named `name` (the repeated sections are taken from it alone), or NULL */
static bdat const *lay_repeated(layers const *const L, char const *name)
{
	for (int i = L->n - 1; i >= 0; i--) {
		if (bdat_section(L->f[i], name) >= 0) {
			return L->f[i];
		}
	}
	return NULL;
}

static bool sec_ints(layers *L, bdat const *f, int s, char const *const key, s64 *const out, int n, bool const exact, s64 const lo, s64 const hi, bool const required)
{
	int const got = dancer_ints(f, s, key, out, n, exact, lo, hi, L->err, sizeof L->err);
	if (got < 0) {
		return false;
	}
	if (got == 0 && required) {
		char m[80]; snprintf(m, sizeof m, "%s is required", key); bdat_fail(f, 0, L->err, sizeof L->err, m); return false;
	}
	return true;
}

static void lay_retargets(layers *L, bust_stage_def *const d)
{
	d->retarget_count = 0;
	bdat const *f = lay_repeated(L, "retarget");
	for (int s = bdat_section_next(f, -1, "retarget"); f && s >= 0 && !L->err[0]; s = bdat_section_next(f, s, "retarget")) {
		if (d->retarget_count >= BUST_CONTENT_RETARGETS) {
			bdat_fail(f, 0, L->err, sizeof L->err, "too many [retarget] sections"); return;
		}
		bust_light_retarget *const x = &d->retargets[d->retarget_count];
		memset(x, 0, sizeof *x);
		x->code = d->code;
		char word[16] = "";
		bdat_text(f, s, "trigger", word, sizeof word);
		int ti = -1;
		for (int k = 0; k < (int)(sizeof TRIGGERS / sizeof TRIGGERS[0]); k++) {
			if (!strcmp(TRIGGERS[k], word)) {
				ti = k;
			}
		}
		if (ti < 0) {
			bdat_fail(f, bdat_key_line(f, s, "trigger"), L->err, sizeof L->err, "an unknown trigger"); return;
		}
		x->trigger = (bust_light_trigger)ti;
		s64 v[9];
		if (!sec_ints(L, f, s, "interval", v, 1, true, -0x80000000LL, 0x7fffffff, true)) {
			return;
		}
		x->interval = (s32)v[0];
		if (x->trigger == BUST_LR_TIER2_EARLY || x->trigger == BUST_LR_TIER2_LATE) {   /* the beat count the early set is under */
			if (!sec_ints(L, f, s, "beat", v, 1, true, -32768, 32767, true)) {
				return;
			}
			x->beat = (s32)v[0];
		}
		for (int b = 0; b < bdat_count(f, s, "blends"); b++) {
			bdat_text_at(f, s, "blends", b, word, sizeof word);
			if (!strcmp(word, "colour")) {
				x->blends |= BUST_LR_COLOUR;
			} else if (!strcmp(word, "matrix")) {
				x->blends |= BUST_LR_MATRIX;
			} else if (!strcmp(word, "euler")) {
				x->blends |= BUST_LR_EULER;
			} else {
				bdat_fail(f, bdat_key_line(f, s, "blends"), L->err, sizeof L->err, "colour, matrix or euler"); return;
			}
		}
		x->nkeys = 2;
		char k[32];
		for (int side = 0; side < 3; side++) {
			snprintf(k, sizeof k, "%s_bk", bust_light_key_name(side));
			if (side == 2 && !bdat_has(f, s, k)) {
				break;   /* light 0's key is optional */
			}
			if (side == 2) {
				x->nkeys = 3;
			}
			bust_light_key *const key = &x->key[side];
			if (!sec_ints(L, f, s, k, v, 3, true, 0, 255, true)) {
				return;
			}
			for (int q = 0; q < 3; q++) {
				key->bk[q] = (u8)v[q];
			}
			snprintf(k, sizeof k, "%s_lcm", bust_light_key_name(side));
			if (!sec_ints(L, f, s, k, v, 9, true, -32768, 32767, true)) {
				return;
			}
			for (int q = 0; q < 9; q++) {
				key->lcm[q] = (s16)v[q];
			}
			snprintf(k, sizeof k, "%s_e0", bust_light_key_name(side));
			if (!sec_ints(L, f, s, k, v, 3, true, -32768, 32767, true)) {
				return;
			}
			for (int q = 0; q < 3; q++) {
				key->e0[q] = (s16)v[q];
			}
			snprintf(k, sizeof k, "%s_e2", bust_light_key_name(side));
			if (!sec_ints(L, f, s, k, v, 3, true, -32768, 32767, true)) {
				return;
			}
			for (int q = 0; q < 3; q++) {
				key->e2[q] = (s16)v[q];
			}
		}
		d->retarget_count++;
	}
}

/* [layer] sections: `under` a node, `over` the nodes it is painted under */
static void lay_layers(layers *L, bust_stage_def *const d)
{
	d->layer_count = 0;
	bdat const *f = lay_repeated(L, "layer");
	for (int s = bdat_section_next(f, -1, "layer"); f && s >= 0 && !L->err[0]; s = bdat_section_next(f, s, "layer")) {
		if (d->layer_count >= BUST_CONTENT_LAYERS) {
			bdat_fail(f, 0, L->err, sizeof L->err, "too many [layer] sections"); return;
		}
		s64 v[BUST_CONTENT_LAYER_OVER];
		if (!sec_ints(L, f, s, "under", v, 1, true, 0, BUST_MAX_NODES - 1, true)) {
			return;
		}
		d->layers[d->layer_count].under = (int)v[0];
		int n = dancer_ints(f, s, "over", v, BUST_CONTENT_LAYER_OVER, false, 0, BUST_MAX_NODES - 1, L->err, sizeof L->err);
		if (n < 1) {
			bdat_fail(f, bdat_key_line(f, s, "over"), L->err, sizeof L->err, "[layer] over: 1 .. 8 nodes"); return;
		}
		d->layers[d->layer_count].over_count = n;
		for (int k = 0; k < n; k++) {
			d->layers[d->layer_count].over[k] = (int)v[k];
		}
		d->layer_count++;
	}
}

static void lay_cyclers_into(layers *L, bust_stage_def *const d, bust_clut_cycler *const all)
{
	bdat const *f = lay_repeated(L, "cycler");
	for (int s = bdat_section_next(f, -1, "cycler"); f && s >= 0 && !L->err[0]; s = bdat_section_next(f, s, "cycler")) {
		if (d->cycler_count >= BUST_CONTENT_CYCLERS) {
			bdat_fail(f, 0, L->err, sizeof L->err, "too many [cycler] sections"); return;
		}
		bust_clut_cycler *const c = &all[d->cycler_count];
		memset(c, 0, sizeof *c);
		static s64 v[2 * BUST_ANIM_MAX_SRC];
		if (!sec_ints(L, f, s, "dst", v, 2, true, 0, 255, true)) {
			return;
		}
		c->dst_res = (u8)v[0]; c->dst_row = (u8)v[1];
		if (!sec_ints(L, f, s, "rows", v, 1, true, 0, 255, true)) {
			return;
		}
		c->rows = (u8)v[0];
		if (!sec_ints(L, f, s, "tier", v, 1, true, 0, 255, true)) {
			return;
		}
		c->trigger_tier = (u8)v[0];
		if (!sec_ints(L, f, s, "first", v, 1, true, 0, 0xffff, true)) {
			return;
		}
		c->first = (u16)v[0];
		if (!sec_ints(L, f, s, "step", v, 1, true, 0, 0xffff, true)) {
			return;
		}
		c->step = (u16)v[0];
		int n = dancer_ints(f, s, "sources", v, 2 * BUST_ANIM_MAX_SRC, false, 0, 255, L->err, sizeof L->err);
		if (n < 2 || (n & 1)) {
			bdat_fail(f, bdat_key_line(f, s, "sources"), L->err, sizeof L->err, "1 .. 64 entry row pairs"); return;
		}
		c->nsrc = (u8)(n / 2);
		for (int k = 0; k < c->nsrc; k++) {
			c->src[k].res = (u8)v[2 * k]; c->src[k].row = (u8)v[2 * k + 1];
		}
		if (!c->step && bdat_has(f, s, "delays")) {
			if (dancer_ints(f, s, "delays", v, c->nsrc, true, 0, 0xffff, L->err, sizeof L->err) != c->nsrc) {
				bdat_fail(f, bdat_key_line(f, s, "delays"), L->err, sizeof L->err, "one delay per source");
				return;
			}
			for (int k = 0; k < c->nsrc; k++) {
				c->delta[k] = (u16)v[k];
			}
		}
		d->cycler_count++;
	}
}

static void lay_texel(layers *L, bust_stage_def *d)
{
	d->texel_count = 0;
	bdat const *f = NULL;
	int ts = lay_table(L, "texel_moves", &f);
	if (ts < 0) {
		return;
	}
	if (bdat_columns(f, ts) != 10 || bdat_rows(f, ts) > BUST_CONTENT_TEXEL_MOVES) {
		bdat_fail(f, 0, L->err, sizeof L->err, "[texel_moves]: rows of 10, not too many"); return;
	}
	for (int i = 0; i < bdat_rows(f, ts); i++) {
		s64 v[10];
		if (bdat_row_ints(f, ts, i, v, 10) != 10) {
			bdat_fail(f, bdat_row_line(f, ts, i), L->err, sizeof L->err, "integers are required"); return;
		}
		bust_texel_move *const x = &d->texel[d->texel_count++];
		x->res = (u8)v[0]; x->pxscale = (u8)v[1]; x->sx = (u8)v[2]; x->sy = (u8)v[3]; x->dx = (u8)v[4]; x->dy = (u8)v[5];
		x->w = (u8)v[6]; x->h = (u8)v[7]; x->frame = (u16)v[8]; x->period = (u16)v[9];
	}
}

static void lay_tables_into(layers *L, bust_stage_def *d, bust_table_def *const all)
{
	bdat const *f = lay_repeated(L, "tables");
	int s = f ? bdat_section(f, "tables") : -1;
	for (int i = 0; s >= 0 && i < bdat_keys(f, s); i++) {
		if (d->table_count >= BUST_CONTENT_TABLES) {
			bdat_fail(f, 0, L->err, sizeof L->err, "too many tables"); return;
		}
		bust_table_def *const x = &all[d->table_count++];
		memset(x, 0, sizeof *x);
		bdat_key_name(f, s, i, x->name, sizeof x->name);
		static s64 v[BUST_CONTENT_TABLE_MAX + 1];
		int n = bdat_key_ints(f, s, i, v, BUST_CONTENT_TABLE_MAX + 1);
		if (n < 0 || n > BUST_CONTENT_TABLE_MAX) {
			bdat_fail(f, 0, L->err, sizeof L->err, "a table of values 0 .. 65535, not too long"); return;
		}
		for (int k = 0; k < n; k++) {
			if (v[k] < 0 || v[k] > 0xffff) {
				bdat_fail(f, 0, L->err, sizeof L->err, "a value 0 .. 65535 is required"); return;
			}
			x->v16[k] = (u16)v[k];
			x->v8[k] = (u8)v[k];
		}
		x->count = n;
	}
}

static int hex_digit(char const c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* A definition's list read at its limit, kept as a block of its count (NULL for none). */
static void *list_kept(void *const all, int const count, size_t const each)
{
	if (!count) {
		bust_free(all); return NULL;
	}
	void *const cut = bust_realloc(all, (size_t)count * each);
	return cut ? cut : all;
}

static void lay_cyclers(layers *L, bust_stage_def *const d)
{
	bust_free(d->cyclers);
	d->cyclers = NULL; d->cycler_count = 0;
	bust_clut_cycler *const all = bust_calloc(BUST_CONTENT_CYCLERS, sizeof *all);
	if (!all) {
		bdat_fail(L->f[0], 0, L->err, sizeof L->err, "no memory for the cyclers"); return;
	}
	lay_cyclers_into(L, d, all);
	d->cyclers = list_kept(all, d->cycler_count, sizeof *all);
}

static void lay_tables(layers *L, bust_stage_def *const d)
{
	bust_free(d->tables);
	d->tables = NULL; d->table_count = 0;
	bust_table_def *const all = bust_calloc(BUST_CONTENT_TABLES, sizeof *all);
	if (!all) {
		bdat_fail(L->f[0], 0, L->err, sizeof L->err, "no memory for the tables"); return;
	}
	lay_tables_into(L, d, all);
	d->tables = list_kept(all, d->table_count, sizeof *all);
}

static void lay_disc_bytes(layers *L, bust_stage_def *d)
{
	memset(&d->disc, 0, sizeof d->disc);
	bdat const *f = lay_repeated(L, "disc_bytes");
	int const s = f ? bdat_section(f, "disc_bytes") : -1;
	int used = 0;
	for (int r = 0; s >= 0 && r < bdat_rows(f, s); r++) {
		s64 off = 0;
		char hex[2 * 64 + 2];
		if (bdat_row_value(f, s, r, 0, &off, NULL, 0) != BDAT_INT || bdat_row_value(f, s, r, 1, NULL, hex, sizeof hex) != BDAT_STRING) {
			bdat_fail(f, bdat_row_line(f, s, r), L->err, sizeof L->err, "[disc_bytes]: an offset and a string of hex bytes are required");
			return;
		}
		size_t const n = strlen(hex) / 2;
		if (off < 0 || strlen(hex) % 2 || !n || d->disc.count >= BUST_DISC_SPANS || used + (int)n > BUST_DISC_BYTES) {
			bdat_fail(f, bdat_row_line(f, s, r), L->err, sizeof L->err, "[disc_bytes]: a bad or too long run");
			return;
		}
		for (size_t k = 0; k < n; k++) {
			int const hi = hex_digit(hex[2 * k]), lo = hex_digit(hex[2 * k + 1]);
			if (hi < 0 || lo < 0) {
				bdat_fail(f, bdat_row_line(f, s, r), L->err, sizeof L->err, "[disc_bytes]: not hex"); return;
			}
			d->disc.bytes[used + (int)k] = (u8)(hi << 4 | lo);
		}
		d->disc.span[d->disc.count].off = (u32)off;
		d->disc.span[d->disc.count].len = (u16)n;
		d->disc.span[d->disc.count].at = (u16)used;
		d->disc.count++;
		used += (int)n;
	}
}

/* One stage from its layers into the content's stage `id` (its charts into the chart ids). */
static void parse_stage_layers(layers *L, bust_content *const c, int const id, int const chart, int const alt_chart, int base, bool own)
{
	bust_stage_def *d = stage_new(c, id);
	d->id = id;
	d->world_div = 1;
	d->own = own;
	if (own) {
		d->file[0] = 0;   /* a stage of its own: no disc file; its code is its definition's (the caller's) */
	} else if (!lay_text(L, "stage", "code", d->code, sizeof d->code) || !lay_text(L, "stage", "file", d->file, sizeof d->file)) {
		bdat_fail(L->f[0], 0, L->err, sizeof L->err, "[stage] code and file are required");
		return;
	}
	s64 v[16 * 2];
	if (lay_ints(L, "stage", "music", v, 2, true, -1, 255) == 2) {
		d->music_channel = (int)v[0]; d->alt_channel = (int)v[1];
	}
	d->chart = chart;
	d->alt_chart = alt_chart;
	d->base = base;
	lay_chart(L, "chart", "sections", &c->chart[d->chart]);
	/* a stage of its own without an alternate chart plays its one chart under both songs */
	if (own && !lay_has(L, "alt_chart")) {
		c->chart[d->alt_chart] = c->chart[d->chart];
	} else {
		lay_chart(L, "alt_chart", "alt_sections", &c->chart[d->alt_chart]);
	}
	if (L->err[0]) {
		return;
	}
	lay_floor(L, &d->floor);
	memset(&d->sounds, 0, sizeof d->sounds);
	if (lay_has(L, "sounds")) {
		if (!lay_need(L, "sounds", "entry", v, 1, 0, 255)) {
			return;
		}
		d->sounds.entry = (int)v[0];
		int n = lay_ints(L, "sounds", "always", v, 8, false, 0, 255);
		for (int k = 0; k < n; k++) {
			d->sounds.always[k] = (int)v[k];
		}
		d->sounds.always_count = n > 0 ? n : 0;
		n = lay_ints(L, "sounds", "pick", v, 8, false, 0, 255);
		for (int k = 0; k < n; k++) {
			d->sounds.pick[k] = (int)v[k];
		}
		d->sounds.pick_count = n > 0 ? n : 0;
		d->sounds.present = !L->err[0];
	}
	{
		bdat const *f = NULL;
		int ts = lay_table(L, "cue_remap", &f);
		d->cue_remap_count = 0;
		for (int i = 0; ts >= 0 && i < bdat_rows(f, ts) && i < 16; i++) {
			if (bdat_row_ints(f, ts, i, v, 2) == 2) {
				d->cue_remap[i][0] = (u16)v[0]; d->cue_remap[i][1] = (u16)v[1]; d->cue_remap_count++;
			} else {
				bdat_fail(f, bdat_row_line(f, ts, i), L->err, sizeof L->err, "a cue and its replacement"); return;
			}
		}
	}
	{
		char sh[16] = "";
		lay_text(L, "stage", "shadows", sh, sizeof sh);
		if (own && !sh[0]) {
			snprintf(sh, sizeof sh, "all");   /* a stage of its own: every dancer casts one unless it says */
		}
		if (!strcmp(sh, "all")) {
			d->shadows = BUST_SHADOWS_ALL;
		} else if (!strcmp(sh, "none")) {
			d->shadows = BUST_SHADOWS_NONE;
		} else if (!strcmp(sh, "special")) {
			d->shadows = BUST_SHADOWS_SPECIAL;
		} else {
			bdat_fail(L->f[0], 0, L->err, sizeof L->err, "[stage] shadows: all, none or special"); return;
		}
	}
	/* the traits (.claude/docs/engine/CONTENT.md "Hand-written data"): the world's divisor, the floor tiles' OT offset, the marker homes */
	lay_text(L, "stage", "song", d->song, sizeof d->song);
	d->master = lay_ints(L, "stage", "master", v, 1, true, 0, 127) == 1 ? (int)v[0] : 0x50;
	d->alt_volume = lay_ints(L, "stage", "alt_volume", v, 1, true, 1, 255) == 1 ? (int)v[0] : 0xe1;   /* the song's title in text, if the hand data names it */
	if (lay_ints(L, "stage", "world_div", v, 1, true, 1, 64) == 1) {
		d->world_div = (int)v[0];
	}
	{
		char cam[16] = "";
		lay_text(L, "stage", "camera", cam, sizeof cam);
		if (cam[0] && strcmp(cam, "special") && strcmp(cam, "normal")) {
			bdat_fail(L->f[0], 0, L->err, sizeof L->err, "[stage] camera: normal or special"); return;
		}
		d->camera_special = !strcmp(cam, "special");
	}
	d->needs_clear = lay_ints(L, "stage", "needs_clear", v, 1, true, 0, 1) == 1 ? (int)v[0] : -1;
	d->versus = lay_ints(L, "stage", "versus", v, 1, true, 0, 1) == 1 ? v[0] != 0 : true;
	d->stage_depth = lay_ints(L, "stage", "stage_depth", v, 1, true, 0, 0x3ff) == 1 ? (int)v[0] : 0;
	if (lay_ints(L, "stage", "dview_cameras", v, 2, true, 0, 255) == 2) {
		d->dview_cameras.first = (int)v[0]; d->dview_cameras.count = (int)v[1];
	}
	d->floor_sort = lay_ints(L, "stage", "floor_sort", v, 1, true, 0, 0x7ff) == 1 ? (int)v[0] : -1;
	if (lay_ints(L, "stage", "markers", v, 2, true, -0x80000000LL, 0x7fffffffLL) == 2) {
		d->markers.node = (int)v[0];
		d->markers.scale = (s32)v[1];
		d->markers.on = true;
	}
	if (L->err[0]) {
		return;
	}
	lay_lights(L, "lights", &d->lights);
	lay_lights(L, "lights_alt", &d->lights_alt);
	lay_retargets(L, d);
	lay_tables(L, d);
	lay_disc_bytes(L, d);
	lay_cyclers(L, d);
	lay_layers(L, d);
	lay_texel(L, d);
}

static void lay_free(layers *const L)
{
	for (int i = 0; i < L->n; i++) {
		bdat_free(L->f[i]);
	}
	L->n = 0;
}

/* The layer files for stage `code` over `base_file` (the generated file to start from): the engine's override and a
 * custom stage's `data`. False with the error when one does not parse. */
static bool lay_open(layers *const L, char const *const base_file, char const *const code, lua_State *const ls)
{
	memset(L, 0, sizeof *L);
	char path[1400], low[16];
	if (base_file) {   /* NULL: a stage of its own, no generated file under its layers */
		L->f[0] = bdat_load(base_file, L->err, sizeof L->err);
		if (!L->f[0]) {
			if (!L->err[0]) {
				snprintf(L->err, sizeof L->err, "%.250s: missing", base_file);
			}
			return false;
		}
		L->n = 1;
	}
	lower(code, low, sizeof low);
	char rel[64];
	snprintf(rel, sizeof rel, "data/stages/%s.bdat", low);
	bust_engine_file(rel, path, sizeof path);   /* a mod's copy wins */
	bdat *const o = bdat_load(path, L->err, sizeof L->err);
	if (L->err[0]) {
		return false;
	}
	if (o) {
		L->f[L->n++] = o;
	}
	/* a custom stage's own: its definition's `data`, relative to the definitions file */
	if (ls) {
		int const top = lua_gettop(ls);
		bust_custom_stage_push_defs(ls);
		lua_getfield(ls, -1, code);
		if (lua_istable(ls, -1)) {
			lua_getfield(ls, -1, "data");
			char const *const data = lua_tostring(ls, -1);
			if (data && *data) {
				char dir[1024];
				snprintf(dir, sizeof dir, "%s", bust_custom_stage_dir_in(ls, code));
				if (data[0] == '/') {
					snprintf(path, sizeof path, "%s", data);
				} else {
					snprintf(path, sizeof path, "%.600s/%.600s", dir, data);
				}
				bdat *const cd = bdat_load(path, L->err, sizeof L->err);
				if (!cd) {
					if (!L->err[0]) {
						snprintf(L->err, sizeof L->err, "custom stages: %.250s: missing", path);
					}
					lua_settop(ls, top); return false;
				}
				L->f[L->n++] = cd;
			}
		}
		lua_settop(ls, top);
	}
	if (!L->n) {
		snprintf(L->err, sizeof L->err, "no data: a stage of its own needs its definition's `data`"); return false;
	}
	return true;
}

/* The custom definitions that make new slots (a code not a disc stage's, a disc `base`), in code order: each the base's
 * generated stage under its own code, with the custom code's engine override and its definition's `data` over it; its charts
 * at 24 + 2 k (+ 1 the alternate). */
static bool add_custom_slots(bust_content *const c, lua_State *const L)
{
	int const top = lua_gettop(L);
	bust_custom_stage_push_defs(L);
	int const defs = lua_gettop(L);
	char codes[64][8];
	int n = 0;
	lua_pushnil(L);
	while (lua_next(L, defs) && n < 64) {
		if (lua_type(L, -2) == LUA_TSTRING && lua_istable(L, -1) && strlen(lua_tostring(L, -2)) < 8) {
			snprintf(codes[n++], 8, "%s", lua_tostring(L, -2));
		}
		lua_pop(L, 1);
	}
	/* in code order, the engine's debug stage first (it always has a slot) */
	#define SLOT_KEY(cd) (strcmp(cd, BUST_DEBUG_STAGE) ? 1 : 0)
	for (int a = 0; a < n; a++) {
		for (int b = a + 1; b < n; b++) {
			if (SLOT_KEY(codes[b]) < SLOT_KEY(codes[a]) || (SLOT_KEY(codes[b]) == SLOT_KEY(codes[a]) && strcmp(codes[b], codes[a]) < 0)) {
				char t[8]; memcpy(t, codes[a], 8); memcpy(codes[a], codes[b], 8); memcpy(codes[b], t, 8);
			}
		}
	}
	#undef SLOT_KEY
	bool ok = true;
	for (int k = 0; k < n; k++) {
		if (!ok) {
			break;
		}
		bool disc = false;
		for (int i = 0; i < BUST_CONTENT_STAGES; i++) {
			if (!strcmp(stage_at(c, i)->code, codes[k])) {
				disc = true;
			}
		}
		if (disc) {
			continue;
		}
		lua_getfield(L, defs, codes[k]);
		int const def = lua_gettop(L);
		lua_getfield(L, def, "base");
		char const *const bc = lua_tostring(L, -1);
		bool const own = !bc;   /* no base: a stage of its own (.claude/docs/engine/STAGES.md) */
		int base = -1;
		for (int i = 0; bc && i < BUST_CONTENT_STAGES; i++) {
			if (!strcmp(stage_at(c, i)->code, bc)) {
				base = i;
			}
		}
		lua_pop(L, 1);
		if (!own && base < 0) {
			bust_errorf("custom stages: %s: its `base` %s is not a disc stage of this content\n", codes[k], bc); lua_settop(L, defs); continue;
		}
		if (c->stage_count >= BUST_STAGES_MAX) {
			bust_warnf("custom stages: more than %d new slots\n", BUST_CUSTOM_SLOTS); lua_settop(L, defs); break;
		}
		int const id = c->stage_count, slot = id - BUST_CONTENT_STAGES;
		char path[1200], low[16];
		if (!own) {
			lower(stage_new(c, base)->code, low, sizeof low);
			snprintf(path, sizeof path, "%s/stages/%s.bdat", g_shared_dir, low);
		}
		layers ly;
		/* lay_open names the definition's `data` by the slot's code: set it first (the parse keeps a disc base's) */
		snprintf(stage_new(c, id)->code, sizeof stage_new(c, id)->code, "%.7s", codes[k]);
		ok = lay_open(&ly, own ? NULL : path, codes[k], L);
		if (ok) {
			parse_stage_layers(&ly, c, id, 24 + 2 * slot, 25 + 2 * slot, own ? id : base, own);
			ok = !ly.err[0];
		}
		if (!ok) {
			bust_errorf("content: custom stage %s: %s\n", codes[k], ly.err);
		}
		lay_free(&ly);
		stage_new(c, id)->fallback = !strcmp(codes[k], BUST_DEBUG_STAGE);
		snprintf(stage_new(c, id)->code, sizeof stage_new(c, id)->code, "%.7s", codes[k]);
		lua_getfield(L, def, "name");
		snprintf(stage_new(c, id)->name, sizeof stage_new(c, id)->name, "%.31s", lua_isstring(L, -1) ? lua_tostring(L, -1) : codes[k]);
		lua_pop(L, 1);
		if (ok) {
			c->stage_count++;
		} else {
			stage_drop(c, id);
		}
		ok = true;   /* one stage's error leaves that stage out, not the rest */
		lua_settop(L, defs);
	}
	lua_settop(L, top);
	return ok;
}

/* A dancer code's id in the content being loaded (the rules' ladder names its opponents by code). */
static int rules_code_id(char const *const code, void *const user)
{
	bust_content const *const c = (bust_content const *)user;
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		if (dancer_at(c, i)->code[0] && !strcmp(dancer_at(c, i)->code, code)) {
			return i;
		}
	}
	return -1;
}

/* A dancer's stage (.claude/docs/engine/CONTENT.md "The roster"): its [dancer] stage, else the stage of its own code, else its
 * base's. A dancer without one stays (stage_id -1): a round against it does not start (the notice). Then the rule rows a dancer shares ([dancer] rules). */
static void resolve_dancers(bust_content *const c)
{
	for (int pass = 0; pass < 2; pass++) {   /* a custom dancer's base first resolves in pass 0 */
		for (int i = 0; i < BUST_ROSTER_MAX; i++) {
			bust_char_def *d = dancer_at(c, i);
			if (!d->code[0] || (pass == 0) != (d->base[0] == 0)) {
				continue;
			}
			char const *const want = d->stage[0] ? d->stage : d->code;
			d->stage_id = -1;
			for (int k = 0; k < c->stage_count; k++) {
				if (stage_at(c, k)->code[0] && !strcmp(stage_at(c, k)->code, want)) {
					d->stage_id = k; break;
				}
			}
			if (d->stage_id < 0 && d->base[0] && !d->stage[0]) {
				int const b = rules_code_id(d->base, c);
				if (b >= 0) {
					d->stage_id = dancer_at(c, b)->stage_id;
				}
			}
			if (d->rules[0]) {
				int const from = rules_code_id(d->rules, c);
				if (from >= 0) {
					bust_rules_share(i, from);
				} else {
					bust_errorf("content: dancer %s: rules = %s is not a dancer\n", d->code, d->rules);
				}
			}
		}
	}
	/* a dancer without a stage dances on the debug stage (.claude/docs/engine/STAGES.md); without the debug stage either, a round against it says so */
	int debug = -1;
	for (int k = 0; k < c->stage_count; k++) {
		if (stage_at(c, k)->fallback) {
			debug = k;
		}
	}
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		bust_char_def *d = dancer_at(c, i);
		if (!d->code[0] || d->stage_id >= 0) {
			continue;
		}
		d->stage_id = debug;
		bust_errorf("content: dancer %s has no stage (%s%s is not a stage of this content): %s\n", d->code,
			d->stage[0] ? "its stage = " : "", d->stage[0] ? d->stage : d->code, debug >= 0 ? "it dances on the debug stage" : "a round against it cannot start");
	}
}

int bust_debug_stage_id(void)
{
	for (int k = 0; g_content.loaded && k < g_content.stage_count; k++) {
		if (stage_at(&g_content, k)->fallback) {
			return k;
		}
	}
	return -1;
}

/* The Dance View without the content's table (a content root without the disc's frontend): the engine's own, the moves by
 * the names of the clip slots they play (moves_default) in the original's order of kinds (the commands, the finishes, the
 * solos, then the states, the falls, the wins and losses, the fevers), the commands 4 beats long, the finishes and the falls 8,
 * the solos their bars, the fevers 32, the states their own length; the original's layout. */
static void view_defaults(bust_ui_def *const u)
{
	/* a content's table (its labels present) stays; a move it names with an empty string (the Japanese EXE's names: text
	 * the menus' font cannot draw, extracted empty) takes the engine's name of its move id (empty names must not read
	 * as no table, or the Japanese labels and places would be replaced by the engine's) */
	if (u->view_label[BUST_VIEW_S_ROUTE][0]) {
		bool unnamed = false;
		for (int i = 0; i < BUST_VIEW_MOVES; i++) {
			unnamed = unnamed || !u->view_move_name[i][0];
		}
		bust_ui_def *const own = unnamed ? bust_calloc(1, sizeof *own) : NULL;   /* the engine's table, for its names */
		if (!own) {
			return;
		}
		view_defaults(own);
		for (int i = 0; i < BUST_VIEW_MOVES; i++) {
			if (u->view_move_name[i][0]) {
				continue;
			}
			for (int k = 0; k < BUST_VIEW_MOVES; k++) {
				if (own->view_move_id[k] == u->view_move_id[i]) {
					snprintf(u->view_move_name[i], BUST_UI_STR, "%s", own->view_move_name[k]); break;
				}
			}
		}
		bust_free(own);
		return;
	}
	static char const *const letters[29] = { "NEUTRAL", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P",
		"Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "ZZ", "ZZZ" };
	static struct { u8 id, beats; char const *name; } const rest[] = {
		{ 50, 4, "SOLO 4 A" }, { 60, 4, "SOLO 4 B" }, { 70, 4, "SOLO 4 C" }, { 51, 8, "SOLO 8 A" }, { 61, 8, "SOLO 8 B" },
		{ 71, 8, "SOLO 8 C" }, { 52, 16, "SOLO 16 A" }, { 62, 16, "SOLO 16 B" }, { 72, 16, "SOLO 16 C" },
		{ 106, 0, "WAIT" }, { 100, 0, "WALK" }, { 105, 0, "INDIVIDUAL" }, { 110, 4, "ATTACK 1" }, { 111, 4, "ATTACK 2" },
		{ 170, 4, "DODGE" }, { 120, 0, "HIT 1" }, { 121, 0, "HIT 2" }, { 122, 4, "HIT 3" }, { 124, 0, "CAUGHT" }, { 123, 0, "TIRED" },
		{ 200, 8, "DOWN 1" }, { 201, 8, "DOWN 2" }, { 202, 8, "DOWN 3" }, { 140, 0, "WIN 1" }, { 141, 0, "WIN 2" },
		{ 142, 0, "WIN 3" }, { 150, 0, "LOSE 1" }, { 151, 0, "LOSE 2" }, { 160, 32, "FEVER 1" }, { 161, 32, "FEVER 2" },
	};
	int n = 0;
	for (int k = 0; k < 29; k++, n++) {
		snprintf(u->view_move_name[n], BUST_UI_STR, "%s", letters[k]); u->view_move_id[n] = (u8)k; u->view_move_beats[n] = 4;
	}
	for (int k = 1; k <= 7; k++, n++) {
		snprintf(u->view_move_name[n], BUST_UI_STR, "FINISH %d", k); u->view_move_id[n] = (u8)(28 + k); u->view_move_beats[n] = 8;
	}
	for (size_t k = 0; k < sizeof rest / sizeof rest[0] && n < BUST_VIEW_MOVES; k++, n++) {
		snprintf(u->view_move_name[n], BUST_UI_STR, "%s", rest[k].name);
		u->view_move_id[n] = rest[k].id;
		u->view_move_beats[n] = rest[k].beats;
	}
	static u8 const presets[8] = { 1, 2, 4, 7, 11, 16, 22, 29 };   /* each preset's steps from these, one further per bit */
	memcpy(u->view_preset_base, presets, sizeof presets);
	static char const *const labels[BUST_VIEW_LABELS] = { "ROUTE", "NO.%2d", "SPEED", "CAMERA", "RANDOM", "CAMERA", "MOVE",
		"MENU", "OK", "ZOOM OUT", "ZOOM IN", "BACK" };
	for (int i = 0; i < BUST_VIEW_LABELS; i++) {
		snprintf(u->view_label[i], BUST_UI_STR, "%s", labels[i]);
	}
	u->view_x_label = 364; u->view_x_display = 76; u->view_x_cross = 344; u->view_x_onoff = 232; u->view_x_onoff_free = 232;
	static s16 const cam[10] = { 16, 212, 144, 212, 340, 212, 144, 212, 340, 212 };
	memcpy(u->view_cam_pos, cam, sizeof cam);
}

/* The names in text over everything else (.claude/docs/engine/CONTENT.md "Names"): data/names.bdat, from a mod or the engine's
 * scripts, [dancers: code name] and [songs: code title] by code. The repository ships none; tools/text/song_titles_ocr.py writes
 * one from the disc's art. */
static void apply_names(bust_content *const c)
{
	char path[1200], err[300] = "";
	bust_engine_file("data/names.bdat", path, sizeof path);
	bdat *const f = bdat_load(path, err, sizeof err);
	if (!f) {
		if (err[0]) {
			bust_errorf("content: %s\n", err);
		}
		return;
	}
	for (int kind = 0; kind < 2; kind++) {
		int const sec = bdat_section(f, kind ? "songs" : "dancers");
		if (sec < 0) {
			continue;
		}
		if (bdat_columns(f, sec) != 2) {
			bust_errorf("content: %s: [%s: code %s] is required\n", path, kind ? "songs" : "dancers", kind ? "title" : "name"); continue;
		}
		for (int i = 0; i < bdat_rows(f, sec); i++) {
			char code[8], text[48];
			bdat_row_text(f, sec, i, 0, code, sizeof code);
			bdat_row_text(f, sec, i, 1, text, sizeof text);
			bool hit = false;
			if (!kind) {
				for (int k = 0; k < BUST_ROSTER_MAX; k++) {
					if (dancer_at(c, k)->code[0] && !strcmp(dancer_at(c, k)->code, code)) {
						snprintf(dancer_at(c, k)->name, sizeof dancer_at(c, k)->name, "%.*s", (int)sizeof dancer_at(c, k)->name - 1, text); hit = true;
					}
				}
			} else {
				for (int k = 0; k < c->stage_count; k++) {
					if (stage_at(c, k)->code[0] && !strcmp(stage_at(c, k)->code, code)) {
						snprintf(stage_new(c, k)->song, sizeof stage_new(c, k)->song, "%s", text); hit = true;
					}
				}
			}
			if (!hit) {
				bust_errorf("content: %s:%d: no %s %s (the row is left out)\n", path, bdat_row_line(f, sec, i), kind ? "stage" : "dancer", code);
			}
		}
	}
	bdat_free(f);
}

/* The content read into `c` (zeroed): the stages, the dancers, the rules, the moves, the UI and the modules. False when
 * something it cannot do without is missing or wrong. */
static bool content_read(bust_script *s, bust_content *const c)
{
	lua_State *const L = bust_script_state(s);
	/* the stages: stages/stages.bdat lists the disc's (id code; ids 0 .. 11), each in stages/<code>.bdat (.claude/docs/engine/CONTENT.md);
	 * a stage whose file is missing or malformed is left out (a hole: no code), reported */
	char path[1200], err[300] = "";
	snprintf(path, sizeof path, "%s/stages/stages.bdat", g_shared_dir);
	bdat *const list = bdat_load(path, err, sizeof err);
	if (!list) {
		bust_warnf("content: %s: no stages\n", err[0] ? err : "no stages/stages.bdat");
	}
	int sec = list ? bdat_section(list, "stages") : -1;
	if (list && bdat_columns(list, sec) != 2) {
		bust_errorf("content: %s: [stages: id code] is required\n", path); sec = -1;
	}
	for (int i = 0; sec >= 0 && i < bdat_rows(list, sec); i++) {
		char idt[8], code[8], low[16];
		bdat_row_text(list, sec, i, 0, idt, sizeof idt);
		bdat_row_text(list, sec, i, 1, code, sizeof code);
		int const id = atoi(idt);
		if (id < 0 || id >= BUST_CONTENT_STAGES || stage_at(c, id)->code[0]) {
			bust_errorf("content: %s:%d: a new id 0 .. 11 is required (the row is left out)\n", path, bdat_row_line(list, sec, i)); continue;
		}
		lower(code, low, sizeof low);
		char sp[1200];
		snprintf(sp, sizeof sp, "%s/stages/%s.bdat", g_shared_dir, low);
		layers ly;
		bool ok = lay_open(&ly, sp, code, L);
		if (ok) {
			parse_stage_layers(&ly, c, id, id, id + BUST_CONTENT_STAGES, id, false);
			ok = !ly.err[0];
		}
		if (!ok) {
			bust_errorf("content: stage %s is left out: %s\n", code, ly.err);
			stage_drop(c, id);
		}
		lay_free(&ly);
	}
	bdat_free(list);
	c->stage_count = BUST_CONTENT_STAGES;
	bool ok = add_custom_slots(c, L);
	bust_rules_begin();
	load_music(g_shared_dir);
	if (ok && load_characters(s, c)) {
		char rerr[300];
		if (!bust_rules_load_shared(g_shared_dir, rules_code_id, c, rerr, sizeof rerr)) {
			bust_errorf("content: %s\n", rerr); ok = false;
		}
	} else {
		ok = false;
	}
	if (!ok || !load_moves(s, &c->moves) || !load_ui(&c->ui) ||
		!install_module_tables(L, c) || !load_modules(s, c) || !load_character_modules(s, c)) {
		return false;
	}
	resolve_dancers(c);
	{   /* a dancer without rule rows takes the engine's (data/rules_default.bdat); content without a ladder runs the roster */
		int ids[BUST_ROSTER_MAX], n = 0;
		for (int i = 0; i < BUST_ROSTER_MAX; i++) {
			if (!dancer_at(c, i)->code[0]) {
				continue;
			}
			if (!bust_rules_staged_dancer(i)) {
				bust_rules_default_dancer(i);
			}
			ids[n++] = i;
		}
		bust_rules_default_ladder(ids, n);
	}
	apply_names(c);
	view_defaults(&c->ui);
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {   /* the HUD's plates: the dancer's own name (a custom one without: its code, as the selects) */
		bust_rules_set_name(i, dancer_at(c, i)->name[0] ? dancer_at(c, i)->name : dancer_at(c, i)->base[0] ? dancer_at(c, i)->code : NULL);
	}
	c->loaded = true;
	return true;
}

bool bust_content_load(bust_script *s)
{
	if (!s) {
		return false;
	}
	/* read apart, and in force only when whole; the copy is the read's alone (2 MB, not a static table's) */
	bust_content *const c = bust_calloc(1, sizeof *c);
	bool const ok = c && content_read(s, c);
	if (ok) {
		content_commit(c);
	}
	for (int i = 0; c && !ok && i < BUST_ROSTER_MAX; i++) {
		bust_free(c->character[i]);
	}
	for (int i = 0; c && !ok && i < BUST_STAGES_MAX; i++) {
		stage_parts_free(c->stage[i]);
		bust_free(c->stage[i]);
	}
	if (c && !ok) {
		ui_drop(&c->ui);
	}
	bust_free(c);
	if (!ok) {
		return false;
	}
	g_generation++;
	bust_rules_commit();
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		bust_roster_set_code(i, dancer_at(&g_content, i)->code);   /* the roster's codes */
	}
	bust_effect_api_install(bust_script_state(s));   /* the scripts' engine API */
	bust_stage_api_install(bust_script_state(s));
	bust_ui_api_install(bust_script_state(s));
	bust_settings_api_install(bust_script_state(s));
	for (int i = 0; i < g_content.stage_count; i++) {   /* the records name their stage in the registry itself */
		for (int k = 0; k < stage_at(&g_content, i)->retarget_count; k++) {
			stage_at(&g_content, i)->retargets[k].code = stage_at(&g_content, i)->code;
		}
	}
	return true;
}

/* The version a version.bdat's text states; -1 when it states none. */
static int version_of(char const *const text, size_t n)
{
	char err[160];
	bdat *const f = bdat_parse(text, n, "version.bdat", err, sizeof err);
	int const sec = f ? bdat_section(f, "content") : -1;
	int const version = sec >= 0 ? (int)bdat_int(f, sec, "version", -1) : -1;
	bdat_free(f);
	return version;
}

/* The version of the content in `dir` (its version.bdat); -1 without one. */
static int dir_version(char const *dir)
{
	char probe[1024], err[160];
	snprintf(probe, sizeof probe, "%s/version.bdat", dir);
	bdat *const f = bdat_load(probe, err, sizeof err);
	int const sec = f ? bdat_section(f, "content") : -1;
	int const version = sec >= 0 ? (int)bdat_int(f, sec, "version", -1) : -1;
	bdat_free(f);
	return version;
}

/* The content root ensure_default uses: $BUST_SCRIPTS, else beside the disc tree: a tree in a directory named `disc` or
 * `discs` (a directory of trees: disc/pal, disc/ntsc-u; the data dir's discs/<image> for an image) has its content in
 * <that directory>/../scripts/<tree> (scripts/pal, scripts/ntsc-u), any other tree in <tree>/../scripts; a pack with no
 * tree in <data dir>/scripts/<the edition's boot file>. The language's part is under it in language-<letter>. */
static void default_dir(bust_assets *const assets, char *dir, size_t n)
{
	char const *const env = getenv("BUST_SCRIPTS");
	if (env && *env) {
		snprintf(dir, n, "%s", env); return;
	}
	char const *const root = bust_assets_root(assets);
	if (!root || !root[0]) {
		/* a pack alone: <data dir>/scripts/<the edition's boot file>, so two editions' packs never share a root */
		char const *edition = "";
		bust_pack const *p = bust_assets_pack(assets);
		for (int r = 0; r < BUST_REGION_COUNT; r++) {
			if (!p || edition[0]) {
				break;
			}
			char name[64];
			snprintf(name, sizeof name, "file/%s", bust_region_exe_name((bust_region)r));
			if (bust_pack_find(p, name) >= 0) {
				edition = bust_region_exe_name((bust_region)r);
			}
		}
		snprintf(dir, n, "%sscripts%s%s", bust_data_dir(), edition[0] ? "/" : "", edition);
		return;
	}
	char path[1024];
	snprintf(path, sizeof path, "%s", root);
	size_t len = strlen(path);
	while (len > 1 && path[len - 1] == '/') {
		path[--len] = 0;
	}
	char const *const tree = strrchr(path, '/');
	char const *const tree_name = tree ? tree + 1 : path;
	char parent[1024];
	snprintf(parent, sizeof parent, "%.*s", tree ? (int)(tree - path) : 1, tree ? path : ".");
	char const *const pslash = strrchr(parent, '/');
	char const *const parent_name = pslash ? pslash + 1 : parent;
	int k;
	if ((!strcmp(parent_name, "disc") || !strcmp(parent_name, "discs")) && tree_name[0]) {
		k = snprintf(dir, n, "%s/../scripts/%s", parent, tree_name);
	} else {
		k = snprintf(dir, n, "%s/../scripts", path);
	}
	if (k < 0 || (size_t)k >= n) {
		dir[0] = 0;   /* too long: no directory rather than a cut one (the extraction then reports it) */
	}
}

/* The content a pack carries (bustpack writes content/<path>, generated from the disc at pack time): its version, or
 * -1 when the pack has none. */
static int pack_version(bust_assets *const assets) { return bust_content_pack_version(bust_assets_pack(assets)); }

int bust_content_pack_version(bust_pack *p)
{
	size_t n = 0;
	u8 *d = p ? bust_pack_get(p, "content/version.bdat", &n) : NULL;
	if (d) {
		int const version = version_of((char const *)d, n);
		bust_free(d);
		return version;
	}
	/* a pack from before version 82 states it as a Lua chunk ("return N"): read so that it is told to be another version's */
	char *const chunk = p ? bust_pack_get_text(p, "content/version.lua", &n) : NULL;
	if (!chunk) {
		return -1;
	}
	int version = -1;
	for (size_t i = 0; i + 7 < n; i++) {
		if (!memcmp(chunk + i, "return ", 7) && (i == 0 || chunk[i - 1] == '\n')) {
			version = atoi(chunk + i + 7); break;   /* NUL-terminated: atoi stops at the entry's end */
		}
	}
	bust_free(chunk);
	return version;
}

/* Writes the pack's content/ entries under dir: this engine's version's, or with `any` whatever version the pack holds
 * (its version file goes with them, so the root says what it is). */
static bool unpack_from_pack(bust_assets *const assets, char const *dir, bool const any)
{
	bust_pack const *p = bust_assets_pack(assets);
	if (!p || pack_version(assets) < 0 || (!any && pack_version(assets) != BUST_CONTENT_VERSION)) {
		return false;   /* the shared content and language-e */
	}
	int written = 0;
	for (u32 i = 0; i < bust_pack_count(p); i++) {
		char const *name = bust_pack_name(p, i);
		if (strncmp(name, "content/", 8) != 0) {
			continue;
		}
		char path[1200];
		snprintf(path, sizeof path, "%s/%s", dir, name + 8);
		size_t n = 0;
		u8 *d = bust_pack_get(p, name, &n);
		bool const ok = d && bust_write_file(path, d, n, true);
		bust_free(d);
		if (!ok) {
			return false;
		}
		written++;
	}
	return written > 0;
}

int bust_content_version(void) { return BUST_CONTENT_VERSION; }

bool bust_content_up_to_date(bust_assets *const assets)
{
	if (g_content.loaded) {
		return true;
	}
	char dir[1024];
	default_dir(assets, dir, sizeof dir);
	char ld[1100];
	bust_content_language_dir(dir, ld, sizeof ld);
	bool const pack = pack_version(assets) == BUST_CONTENT_VERSION;
	return (dir_version(dir) == BUST_CONTENT_VERSION || pack) && (dir_version(ld) == BUST_CONTENT_VERSION || (pack && !bust_lang()));
}

char const *bust_content_dir(void) { return g_content_dir[0] ? g_content_dir : NULL; }

/* ── the game data's check ─────────────────────────────────────────────────── */

enum { DATA_PROBLEMS_MAX = 12 };
static char g_data_problem[DATA_PROBLEMS_MAX][160];
static int g_data_problems;

BUST_PRINTF(1, 2)
static void data_problem(char const *const fmt, ...)
{
	if (g_data_problems >= DATA_PROBLEMS_MAX) {
		return;
	}
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_data_problem[g_data_problems++], sizeof g_data_problem[0], fmt, ap);
	va_end(ap);
}

int bust_content_data_problems(void) { return g_data_problems; }
char const *bust_content_data_problem(int i) { return i >= 0 && i < g_data_problems ? g_data_problem[i] : ""; }

/* How many of dir/<sub>'s .bdat files (the index `skip` left out) lack the section `mark`; *files their count. */
static int files_without(char const *dir, char const *const sub, char const *const skip, char const *const mark, int *files, char *first, size_t const first_size)
{
	char path[1200];
	snprintf(path, sizeof path, "%s/%s", dir, sub);
	DIR *const d = opendir(path);
	int lacking = 0;
	*files = 0;
	if (!d) {
		return 0;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		size_t const len = strlen(e->d_name);
		if (len < 6 || strcmp(e->d_name + len - 5, ".bdat") || !strcmp(e->d_name, skip)) {
			continue;
		}
		char fp[1500];
		snprintf(fp, sizeof fp, "%s/%.255s", path, e->d_name);
		FILE *const f = fopen(fp, "r");
		if (!f) {
			continue;
		}
		(*files)++;
		bool has = false;
		char line[512];
		while (!has && fgets(line, sizeof line, f)) {
			has = !strncmp(line, mark, strlen(mark));
		}
		fclose(f);
		if (!has) {
			if (!lacking) {
				snprintf(first, first_size, "%.*s", (int)(len - 5), e->d_name);
			}
			lacking++;
		}
	}
	closedir(d);
	return lacking;
}

/* The game data looked over once the content is in place (bust_content_ensure): a pack made by another version of the
 * engine or laid out another way, and a content root that is not whole, each a line kept for the caller (the log's DATA
 * PROBLEM lines, the notice on the screen, --check-data). What a round would show wrong without a word otherwise: a root
 * made from a pack by the extractors has no floors and no rigs, and draws stiff unlit dancers over black. */
static void data_check(bust_assets *const assets, char const *dir, char const *const ld)
{
	g_data_problems = 0;
	bust_pack const *p = bust_assets_pack(assets);
	char const *const tree = bust_assets_root(assets);
	bool const has_tree = tree && tree[0];
	/* no pack, no disc and no content: the game without its data (the menus run, the screen says NO GAME DATA WAS FOUND) */
	if (!p && !bust_region_detected() && dir_version(dir) < 0) {
		return;
	}
	if (p) {
		int const pv = pack_version(assets);
		if (pv < 0) {
			data_problem("the game data pack holds no content scripts (not made by bustpack's pack or obb, or cut short)");
		} else if (pv != BUST_CONTENT_VERSION) {
			data_problem("the game data pack was made by %s version of the engine (its content is version %d, this engine's is %d)",
				pv < BUST_CONTENT_VERSION ? "an older" : "a newer", pv, BUST_CONTENT_VERSION);
		}
		/* its entries' families: the archives, the content, the plain files, the songs (audio/: an older pack's FLAC songs) */
		static char const *const family[] = { "arc/", "cds/", "content/", "file/", "xa/", "audio/", "mod/", "entries" };
		u32 unknown = 0;
		char first[64] = "";
		for (u32 i = 0; i < bust_pack_count(p); i++) {
			char const *name = bust_pack_name(p, i);
			bool known = false;
			for (size_t k = 0; k < sizeof family / sizeof family[0]; k++) {
				if (known) {
					break;
				}
				known = !strncmp(name, family[k], strlen(family[k]));
			}
			if (!known) {
				if (!unknown) {
					snprintf(first, sizeof first, "%.63s", name);
				}
				unknown++;
			}
		}
		if (unknown) {
			data_problem("the game data pack holds %u entries of a kind this engine does not know (the first: %s): another pack layout", (unsigned)unknown, first);
		}
		int songs = 0;
		for (int k = 0; k < BUST_XA_SONGS; k++) {
			char name[64];
			u64 off = 0, size = 0;
			snprintf(name, sizeof name, BUST_MUSIC_PACK_CHUNKS, k);
			if (bust_pack_stored_range(p, name, &off, &size)) {
				songs++;
			}
		}
		if (!has_tree && songs < BUST_XA_SONGS) {
			data_problem("the game data pack holds %d of the %d songs in this engine's form: an older pack layout, or a pack cut short", songs, BUST_XA_SONGS);
		}
	}
	if (dir_version(dir) != BUST_CONTENT_VERSION) {
		data_problem("the content scripts in %.60s are version %d, this engine's is %d", dir, dir_version(dir), BUST_CONTENT_VERSION);
	}
	if (bust_lang() && dir_version(ld) != BUST_CONTENT_VERSION) {
		data_problem("the language's content scripts are version %d, this engine's is %d", dir_version(ld), BUST_CONTENT_VERSION);
	}
	int files = 0;
	char first[64] = "";
	int lacking = files_without(dir, "dancers", "dancers.bdat", "[rig:", &files, first, sizeof first);
	if (files && lacking) {
		data_problem("%d of the %d dancers' content files have no rig (the first: %s): the content is not whole", lacking, files, first);
	}
	lacking = files_without(dir, "stages", "stages.bdat", "[floor", &files, first, sizeof first);
	if (files && lacking) {
		data_problem("%d of the %d stages' content files have no floor (the first: %s): the content is not whole", lacking, files, first);
	}
	if (!g_data_problems) {
		return;
	}
	bust_errorf("DATA PROBLEM: ==== the game data is not what this engine expects: the picture or the game may be wrong ====\n");
	for (int i = 0; i < g_data_problems; i++) {
		bust_errorf("DATA PROBLEM: %s\n", g_data_problem[i]);
	}
	bust_errorf("DATA PROBLEM: ==== %d found: pack or import the game data again with this version (bustpack pack / obb) ====\n", g_data_problems);
}

bool bust_content_ensure(bust_assets *const assets, char const *const engine_scripts, char const *const dir)
{
	if (!dir) {
		return false;
	}
	char ld[1100];
	bust_content_language_dir(dir, ld, sizeof ld);
	snprintf(g_content_dir, sizeof g_content_dir, "%s", ld);   /* the fonts are the language's */
	/* a root extracted from another edition than the disc's is stale; without a boot file the root's record is the edition */
	bool const other_edition = bust_region_detected() && dir_edition(dir) != BUST_REGION_COUNT && dir_edition(dir) != bust_region_get();
	if (other_edition) {
		bust_infof("content: %s was extracted from the %s edition, the disc is %s: extracting again\n", dir,
			bust_region_name(dir_edition(dir)), bust_region_name(bust_region_get()));
	}
	/* a pack's content (made from the disc when the pack was built: the shared part and English) before the disc */
	/* what cannot be extracted (no disc, no EXE) is not fatal: the load takes what the root has, down to nothing (no dancers,
	 * no stages: the menus still run, .claude/docs/engine/CONTENT.md "Fallbacks") */
	/* A pack alone whose content is another version's: the extractors cannot remake it (they read the disc's archives as
	 * they were, which a pack does not hold: half a root came out, no floors, no rigs, stamped as current and so kept), so
	 * the pack's own content is used whole, under its own version, and the log says the pack wants making again. */
	char const *const tree = bust_assets_root(assets);
	bool const pack_only = bust_assets_pack(assets) && !(tree && tree[0]);
	bool const other_pack = pack_only && pack_version(assets) >= 0 && pack_version(assets) != BUST_CONTENT_VERSION;
	if (other_pack) {
		if (!unpack_from_pack(assets, dir, true)) {
			bust_errorf("content: cannot write the pack's content into %s: going on with what is there\n", dir);
		}
		bust_errorf("content: the game data pack holds content of version %d and this engine's is %d: it was made by another version of the engine; "
			"import or pack the game data again\n", pack_version(assets), BUST_CONTENT_VERSION);
	} else if ((other_edition || dir_version(dir) != BUST_CONTENT_VERSION) && !unpack_from_pack(assets, dir, false) && !bust_content_extract_shared(assets, dir)) {
		bust_errorf("content: cannot extract the content scripts into %s (no disc or no EXE): going on with what is there\n", dir);
	}
	/* English came with the pack's content; another language's is extracted as before */
	if (!(other_pack && !bust_lang()) && (other_edition || dir_version(ld) != BUST_CONTENT_VERSION) && !bust_content_extract_language(assets, ld)) {
		bust_errorf("content: cannot extract the language's content into %s: going on without it\n", ld);
	}
	data_check(assets, dir, ld);
	if (!bust_region_detected() && dir_edition(dir) != BUST_REGION_COUNT) {
		bust_region_set(dir_edition(dir));
	}
	snprintf(g_shared_dir, sizeof g_shared_dir, "%s", dir);
	/* the mods' scripts first (script/mod_files.h): a mod's module replaces the engine's */
	char const *roots[BUST_MODS_MAX + 3];
	int nr = 0;
	for (int i = 0; i < bust_modfiles_count(); i++) {
		if (nr >= BUST_MODS_MAX) {
			break;
		}
		roots[nr++] = bust_modfiles_dir(i);
	}
	roots[nr++] = engine_scripts;
	roots[nr++] = ld;
	roots[nr++] = dir;
	bust_script *const s = bust_script_create(roots, nr);
	g_load_assets = assets;
	bool const ok = s && bust_content_load(s);
	g_load_assets = NULL;
	if (!ok) {
		bust_script_destroy(s); return false;
	}
	/* the state stays: the flow scripts (the menus) run in it */
	bust_script_destroy(g_runtime);
	g_runtime = s;
	g_runtime_gen++;
	bust_script_menu_install();
	return true;
}

bust_script *bust_content_runtime(void) { return g_runtime; }
unsigned bust_content_runtime_gen(void) { return g_runtime_gen; }

void bust_content_set_engine_scripts(char const *const dir) { snprintf(g_engine_dir, sizeof g_engine_dir, "%s", dir ? dir : ""); }

char const *bust_content_engine_scripts(void)
{
	char const *eng = getenv("BUST_ENGINE_SCRIPTS");
	return eng && *eng ? eng : g_engine_dir[0] ? g_engine_dir : "scripts";
}

bool bust_content_reload(bust_assets *const assets)
{
	g_content.loaded = false;
	return bust_content_ensure_default(assets);
}

bool bust_content_ensure_default(bust_assets *const assets)
{
	if (g_content.loaded) {
		return true;
	}
	char dir[1024];
	default_dir(assets, dir, sizeof dir);
	/* the committed scripts: $BUST_ENGINE_SCRIPTS, else the place main set, else ./scripts */
	char const *eng = getenv("BUST_ENGINE_SCRIPTS");
	if (!eng || !*eng) {
		eng = g_engine_dir[0] ? g_engine_dir : "scripts";
	}
	return bust_content_ensure(assets, eng, dir);
}
