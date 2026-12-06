/* completion.c — a save slot's completion (completion.h). */
#include "completion.h"

#include <stdio.h>

#include "lua.h"

#include "../script/content.h"
#include "../script/script.h"

bool bust_completion_disc_set(void)
{
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		if (!bust_roster_has(i) || !bust_content_character_id(i)) {
			return false;
		}
	}
	for (int i = 0; i < BUST_CONTENT_STAGES; i++) {
		if (!bust_content_stage(i)) {
			return false;
		}
	}
	return true;
}

static bool locked(int const id)
{
	bust_char_def const *const cd = bust_content_character_id(id);
	return cd && (cd->needs_clear >= 0 || cd->needs_unlock >= 0);
}

int bust_completion_builtin(bust_records const *const r)
{
	int have = 0, earned = 0;
	for (int i = 0; i < bust_roster_count(); i++) {
		if (!bust_roster_has(i)) {
			continue;
		}
		bool const cleared = r && r->cleared[i] != 0;
		have++;
		earned += cleared;
		if (locked(i)) {
			have++; earned += cleared || bust_records_dancer_open(r, i);
		}
	}
	return have ? earned * 100 / have : -1;
}

/* Source 1: the mod's function, or -1 when there is none or it answers nil (an error is reported once). */
static int scripted(bust_progress const *const g, int const builtin, bool const disc)
{
	static bool reported;
	bust_script *const s = bust_content_runtime();
	if (!s || !bust_script_has_module(s, "completion")) {
		return -1;
	}
	lua_State *const L = bust_script_state(s);
	int top = lua_gettop(L), pct = -1;
	if (!bust_script_require(s, "completion") || !lua_isfunction(L, -1)) {
		if (!reported) {
			bust_errorf("completion: completion.lua does not return a function\n");
		}
		reported = true;
		lua_settop(L, top);
		return -1;
	}
	lua_createtable(L, 0, 9);
	lua_pushboolean(L, disc); lua_setfield(L, -2, "disc");
	if (builtin >= 0) {
		lua_pushinteger(L, builtin); lua_setfield(L, -2, "builtin");
	}
	lua_pushinteger(L, bust_content_stage_count()); lua_setfield(L, -2, "stages");
	lua_pushinteger(L, g->story_wins); lua_setfield(L, -2, "story_wins");
	lua_pushinteger(L, g->songs_played); lua_setfield(L, -2, "songs_played");
	lua_pushinteger(L, g->songs_cleared); lua_setfield(L, -2, "songs_cleared");
	lua_pushinteger(L, g->best_score); lua_setfield(L, -2, "best_score");
	lua_newtable(L);
	int n = 0;
	for (int i = 0; i < bust_roster_count(); i++) {
		if (!bust_roster_has(i)) {
			continue;
		}
		lua_createtable(L, 0, 7);
		lua_pushstring(L, bust_roster_codes[i]); lua_setfield(L, -2, "code");
		lua_pushinteger(L, i); lua_setfield(L, -2, "id");
		lua_pushboolean(L, bust_records_dancer_open(&g->records, i)); lua_setfield(L, -2, "open");
		lua_pushboolean(L, g->records.cleared[i] != 0); lua_setfield(L, -2, "cleared");
		lua_pushboolean(L, locked(i)); lua_setfield(L, -2, "locked");
		lua_pushinteger(L, g->dancer[i].played); lua_setfield(L, -2, "played");
		lua_pushinteger(L, g->dancer[i].best_score); lua_setfield(L, -2, "best_score");
		lua_rawseti(L, -2, ++n);
	}
	lua_setfield(L, -2, "dancers");
	if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
		if (!reported) {
			bust_errorf("completion: %s\n", lua_tostring(L, -1));
		}
		reported = true;
	} else if (lua_isnumber(L, -1)) {
		lua_Number const v = lua_tonumber(L, -1);
		pct = v != v ? -1 : v <= 0 ? 0 : v >= 100 ? 100 : (int)v;   /* NaN: nil */
	}
	lua_settop(L, top);
	return pct;
}

int bust_completion_percent(bust_progress const *const g)
{
	if (!g) {
		return -1;
	}
	bool const disc = bust_completion_disc_set();
	int const builtin = disc ? bust_completion_builtin(&g->records) : -1;
	int const pct = scripted(g, builtin, disc);
	return pct >= 0 ? pct : builtin;
}
