/* disc_params.c — see disc_params.h. */
#include "disc_params.h"

#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lua_util.h"

#include "../emu/overlay.h"
#include "../format/formats.h"
#include "content.h"

u8 const *bust_disc_stage_overlay(bust_assets *const assets, char const *const code, size_t *const size)
{
	/* looked up every time (the archive cache's lookup): a kept pointer outlived the round's archives (battle_setup.c) */
	if (!assets || !code) {
		return NULL;
	}
	char const *file = NULL;
	for (int i = 0; i < bust_content_stage_count(); i++) {
		bust_stage_def const *const d = bust_content_stage(i);
		if (d && !strcmp(d->code, code) && d->file[0]) {
			file = d->file;
		}
	}
	char path[48];
	if (!file) {
		snprintf(path, sizeof path, "%s", bust_assets_stage_path(assets, code)); file = path;
	}
	/* entry 0 through the archive layer: a disc tree's DFS or a pack's raw entry (the same bytes) */
	bust_archive *arc = bust_assets_archive(assets, file);
	size_t dbi_n = 0;
	u8 const *dbi = arc ? bust_archive_raw(arc, 0, &dbi_n) : NULL;
	u32 const dbi_size = (u32)dbi_n;
	if (!dbi || dbi_size < 0x10 || memcmp(dbi, "DBI_", 4)) {
		return NULL;
	}
	*size = dbi_size - 0x10;
	return dbi + 0x10;
}

/* Where a push reads: the content's bytes of the stage (bust_disc_bytes), else the overlay, opened on the first read they
 * do not hold (a mod's descriptor, a root from before [disc_bytes]). */
typedef struct {
	bust_disc_bytes const *disc;
	bust_assets *assets;
	char const *code;
	u8 const *ovl;
	size_t size;
	bool opened;
} view;

static int g_overlay_opens;
int bust_disc_params_overlay_opens(void) { return g_overlay_opens; }

static bool read_u(view *const v, u32 const addr, int const bytes, u32 *const out)
{
	/* a PAL overlay address as an offset into this edition's overlay (the current stage's map, game/region.h) */
	if (addr < BUST_OVL_STAGE_BASE) {
		return false;
	}
	u32 const off = bust_ra(addr) - BUST_OVL_STAGE_LOAD;
	u8 const *p = NULL;
	for (int i = 0; v->disc && i < v->disc->count && !p; i++) {
		if (off >= v->disc->span[i].off && off + (u32)bytes <= v->disc->span[i].off + v->disc->span[i].len) {
			p = v->disc->bytes + v->disc->span[i].at + (off - v->disc->span[i].off);
		}
	}
	if (!p) {
		if (!v->opened) {
			v->opened = true; v->ovl = bust_disc_stage_overlay(v->assets, v->code, &v->size); g_overlay_opens++;
		}
		if (!v->ovl || off + (u32)bytes > v->size) {
			return false;
		}
		p = v->ovl + off;
	}
	*out = bytes == 1 ? p[0] : bytes == 2 ? rd16(p) : rd32(p);
	return true;
}

/* the instruction immediate at addr (disc_params.h) */
static bool imm_at(view *v, u32 const addr, bool const wide, s64 *const out)
{
	u32 w;
	if (!read_u(v, addr, 4, &w)) {
		return false;
	}
	u32 const op = w >> 26, imm = w & 0xffff;
	s64 const simm = (s16)(u16)imm;
	switch (op) {
	case 0x08: case 0x09: case 0x0a: case 0x0b: *out = simm; return true;
	case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x28: case 0x29: case 0x2b: *out = simm; return true;   /* a load's or store's offset */
	case 0x0c: case 0x0d: case 0x0e: *out = imm; return true;
	case 0x0f: {
		s64 c = (s64)(s32)(imm << 16);
		u32 n;
		if (wide && read_u(v, addr + 4, 4, &n)) {   /* a 32-bit constant, unsigned */
			u32 nop = n >> 26, u = imm << 16;
			if (nop == 0x09) {
				u += (u32)(s32)(s16)(u16)(n & 0xffff);
			} else if (nop == 0x0d) {
				u |= n & 0xffff;
			}
			c = u;
		}
		*out = c;
		return true;
	}
	default: return false;
	}
}

static void push_resolved(lua_State *L, int idx, view *v);

static void push_descriptor(lua_State *L, int const t, view *v)
{
	char const *const code = v->code ? v->code : "?";
	lua_getfield(L, t, "disc");
	char const *const kind = lua_tostring(L, -1);
	char k[8];
	snprintf(k, sizeof k, "%s", kind ? kind : "");
	lua_pop(L, 1);
	u32 const at = (u32)bust_lua_int_field(L, t, "at", 0);
	if (!strcmp(k, "seq")) {   /* first, first + step, ...: n of them, or up to (not including) `to` */
		lua_Integer sv[4] = { 0, 1, 0, 0 };
		bool have[4] = { false, true, false, false };
		static char const *const f[4] = { "first", "step", "n", "to" };
		for (int i = 0; i < 4; i++) {
			lua_getfield(L, t, f[i]);
			if (!lua_isnil(L, -1)) {
				push_resolved(L, -1, v);
				if (lua_isinteger(L, -1)) {
					sv[i] = lua_tointeger(L, -1); have[i] = true;
				}
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
		}
		lua_Integer const n = have[2] ? sv[2] : have[3] && sv[1] ? (sv[3] - sv[0] + sv[1] - (sv[1] > 0 ? 1 : -1)) / sv[1] : 0;
		if (!have[0] || n <= 0 || n > 4096) {
			bust_errorf("disc params: %s: a bad sequence at %#x\n", code, at); lua_pushnil(L); return;
		}
		lua_createtable(L, (int)n, 0);
		for (lua_Integer i = 0; i < n; i++) {
			lua_pushinteger(L, sv[0] + i * sv[1]); lua_rawseti(L, -2, i + 1);
		}
		return;
	}
	if (!strcmp(k, "shamt")) {   /* a shift instruction's amount */
		u32 w;
		if (!read_u(v, at, 4, &w) || (w >> 26) != 0 || (w & 0x3f) > 3) {
			bust_errorf("disc params: %s: no shift at %#x\n", code, at); lua_pushnil(L); return;
		}
		lua_pushinteger(L, (w >> 6) & 31);
		return;
	}
	if (!strcmp(k, "imm")) {
		lua_getfield(L, t, "wide");
		bool const wide = lua_toboolean(L, -1);
		lua_pop(L, 1);
		s64 x;
		if (!imm_at(v, at, wide, &x)) {
			bust_errorf("disc params: %s: no immediate at %#x\n", code, at); lua_pushnil(L); return;
		}
		lua_getfield(L, t, "neg");
		if (lua_toboolean(L, -1)) {
			x = -x;
		}
		lua_pop(L, 1);
		lua_pushinteger(L, (lua_Integer)(x >> bust_lua_int_field(L, t, "shr", 0)));
		return;
	}
	int const bytes = k[1] == '8' ? 1 : k[1] == '1' ? 2 : 4;
	bool const sign = k[0] == 's';
	if ((k[0] != 'u' && k[0] != 's') || (k[1] != '8' && strcmp(k + 1, "16") && strcmp(k + 1, "32"))) {
		bust_errorf("disc params: %s: unknown kind %s\n", code, k);
		lua_pushnil(L);
		return;
	}
	lua_Integer const n = bust_lua_int_field(L, t, "n", 0), stride = bust_lua_int_field(L, t, "stride", bytes), group = bust_lua_int_field(L, t, "group", 0);
	lua_Integer const keep = bust_lua_int_field(L, t, "keep", group);
	lua_Integer const count = n > 0 ? n : 1;
	if (n > 0) {
		lua_createtable(L, (int)(group > 0 ? n / group : n), 0);
	}
	for (lua_Integer i = 0; i < count; i++) {
		u32 w;
		if (!read_u(v, at + (u32)(i * stride), bytes, &w)) {
			bust_errorf("disc params: %s: %s at %#x out of the overlay\n", code, k, at + (u32)(i * stride));
			if (n > 0) {
				lua_pop(L, 1);
			}
			lua_pushnil(L);
			return;
		}
		lua_Integer const x = sign ? (bytes == 1 ? (lua_Integer)(s8)w : bytes == 2 ? (lua_Integer)(s16)w : (lua_Integer)(s32)w) : (lua_Integer)w;
		if (n <= 0) {
			lua_pushinteger(L, x); return;
		}
		if (group > 0) {
			if (i % group == 0) {
				lua_createtable(L, (int)group, 0);
			}
			if (i % group < keep) {
				lua_pushinteger(L, x); lua_rawseti(L, -2, (i % group) + 1);
			}
			if (i % group == group - 1 || i == count - 1) {
				lua_rawseti(L, -2, (i / group) + 1);
			}
		} else {
			lua_pushinteger(L, x);
			lua_rawseti(L, -2, i + 1);
		}
	}
}

static void push_resolved(lua_State *L, int idx, view *v)
{
	idx = lua_absindex(L, idx);
	if (!lua_istable(L, idx)) {
		lua_pushvalue(L, idx); return;
	}
	lua_getfield(L, idx, "disc");
	bool const desc = lua_isstring(L, -1);
	lua_pop(L, 1);
	if (desc) {
		push_descriptor(L, idx, v); return;
	}
	lua_newtable(L);
	int const out = lua_gettop(L);
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		lua_pushvalue(L, -2);                         /* key */
		push_resolved(L, -2, v);                      /* value */
		lua_rawset(L, out);
		lua_pop(L, 1);
	}
}

/* While held, the pushes leave the archives they open to the holder (bust_disc_params_hold). */
static bool g_hold;

void bust_disc_params_hold(bool const on) { g_hold = on; }

/* Whether the value at idx holds a descriptor anywhere. */
static bool has_descriptor(lua_State *L, int idx)
{
	idx = lua_absindex(L, idx);
	if (!lua_istable(L, idx)) {
		return false;
	}
	lua_getfield(L, idx, "disc");
	bool const desc = lua_isstring(L, -1);
	lua_pop(L, 1);
	if (desc) {
		return true;
	}
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		if (has_descriptor(L, -1)) {
			lua_pop(L, 2); return true;
		}
		lua_pop(L, 1);
	}
	return false;
}

void bust_disc_params_push(lua_State *L, int idx, bust_assets *const assets, char const *const code, int const stage_id, bust_disc_bytes const *const disc)
{
	view v = { disc, assets, code ? code : "?", NULL, 0, false };
	/* a value without a descriptor is copied as it is */
	if (!has_descriptor(L, idx)) {
		push_resolved(L, idx, &v); return;
	}
	int const mark = assets ? bust_assets_mark(assets) : 0;
	bust_region_set_stage(stage_id);   /* the descriptors' addresses are in this stage's overlay (its base's, a custom slot) */
	push_resolved(L, idx, &v);
	bust_region_set_stage(-1);
	/* the values are Lua's now: a stage archive opened for them alone goes (one a round keeps stays: assets.h) */
	if (assets && v.opened && !g_hold) {
		bust_assets_release_since(assets, mark);
	}
}
