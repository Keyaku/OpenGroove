/* test_kapo_replay.c — KAPO's opening panels (scripts/stages/swing_panels.lua with KAPO's parameters) against a per-frame
 * capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 10, player 1's score held across tiers 1, 2, 1, 2, with
 * BD_REGIONS="0x801e4740:0x10,smat+0:20@20*36" writes per battle frame the panels' angle (u16 0x801e4748) and speed (byte
 * 0x801e474b). For every frame whose angle or speed changed the test runs one frame of the script from the previous
 * frame's state (the tier change seen against the tier at the last change) and compares both.
 *
 * Capture: proprietary/re/kapo/dump.bin (or BUST_KAPO_CAPTURE); game data, skipped without it.
 */
#include "lauxlib.h"
#include "lua.h"

#include "../src/format/assets.h"
#include "../src/game/chart.h"
#include "../src/script/content.h"
#include "../src/script/disc_params.h"
#include "../src/script/script.h"
#include "testutil.h"

/* The script and KAPO's entry, kept in the global `replay`. */
static char const SETUP[] =
	"local M = require('stages.swing_panels'); local P\n"
	"for _, e in ipairs(require('stage_modules').KAPO) do if type(e) == 'table' and e.script == 'stages.swing_panels' then P = e end end\n"
	"replay = { M = M, self = { params = P } }\n";

/* One frame from (tier_prev, angle, speed) at `tier`; the angle and speed after it. */
static bool step(lua_State *L, int const tier_prev, int const angle, int const speed, int tier, int const dt, int *const angle_out, int *const speed_out)
{
	char src[400];
	snprintf(src, sizeof src, "local s = replay.self; s.on, s.tier_prev, s.angle, s.speed = true, %d, %d, %d; "
		"replay.M.frame(s, { tier = %d }, %d); return s.angle, s.speed", tier_prev, angle, speed, tier, dt);
	if (luaL_loadstring(L, src) != LUA_OK || lua_pcall(L, 0, 2, 0) != LUA_OK) {
		printf("  %s\n", lua_tostring(L, -1)); lua_settop(L, 0); return false;
	}
	*angle_out = (int)lua_tointeger(L, -2);
	*speed_out = (int)lua_tointeger(L, -1);
	lua_pop(L, 2);
	return true;
}

enum { BLK = 16 + 16 + 0x20 * 36 };

int main(int const argc, char **const argv)
{
	char root[1024], p[1200];
	bust_assets *const as = argc > 1 ? bust_assets_open(argv[1]) : NULL;
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_script *const sc = bust_content_runtime();
	lua_State *L = bust_script_state(sc);
	if (!bust_script_run_string(sc, SETUP, "=replay")) {
		printf("FAIL: the script: %s\n", bust_script_error(sc)); return 1;
	}
	lua_getglobal(L, "replay");   /* the entry's disc descriptors read from KAPO's overlay */
	lua_getfield(L, -1, "self");
	lua_getfield(L, -1, "params");
	int const kapo = bust_stage_base(bust_chart_stage_of("KAPO"));
	bust_disc_params_push(L, -1, as, "KAPO", kapo, bust_content_stage(kapo) ? &bust_content_stage(kapo)->disc : NULL);
	lua_setfield(L, -3, "params");
	lua_pop(L, 3);
	char const *const env = getenv("BUST_KAPO_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/kapo/dump.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	int frames = (int)(d.size / BLK), steps = 0, ok = 0, last_tier = -1, tier_seen = -1;
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *m0 = d.data + (size_t)i * BLK, *m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		if (last_tier < 0) {
			last_tier = (int)rd32(m0 + 8);
		}
		int tier = (int)rd32(m1 + 8);
		bool const changed = rd16(m0 + 24) != rd16(m1 + 24) || m0[27] != m1[27];
		if (!changed && tier == tier_seen) {
			continue;
		}
		int ka = 0, ks = 0;
		if (!step(L, last_tier, rd16(m0 + 24), m0[27], tier, (int)rd32(m1 + 12), &ka, &ks)) {
			printf("FAIL: the script's frame\n"); return 1;
		}
		tier_seen = tier;
		bool const good = ka == rd16(m1 + 24) && ks == m1[27];
		if (!changed && good) {
			last_tier = tier; continue;
		}   /* the tier moved on a frame the panels did not */
		if (!changed && !good) {
			continue;                         /* the frame the tier's change waits for */
		}
		last_tier = tier;
		steps++;
		if (good) {
			ok++;
		} else if (steps - ok <= 8) {
			printf("  frame %u: angle %d/%u speed %d/%u\n", rd32(m0), ka, rd16(m1 + 24), ks, m1[27]);
		}
	}
	printf("panels: %d of %d changed frames step\n", ok, steps);
	blob_free(&d);
	if (ok != steps || !steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
