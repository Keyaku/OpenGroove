/* console.c — the debug console (console.h). */
#include "console.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../format/sfx.h"
#include "../format/texture.h"
#include "../game/ambience.h"
#include "../game/chart.h"
#include "../game/roster.h"
#include "../gfx/gfx.h"
#include "../script/content.h"
#include "../script/mod_check.h"
#include "../script/mod_files.h"
#include "../script/script_prof.h"
#include "hud.h"
#include "paths.h"
#include "scene.h"
#include "settings_console.h"
#include "shaders.h"

static char const *const mod_names[] = { "player_attacks", "cpu_attacks", "player_start", "cpu_start", "player_growth",
	"cpu_growth", "limit", "broken", "self_attack", "giant" };

void bust_console_init(bust_console *c)
{
	memset(c, 0, sizeof *c);
	c->want_pause = -1;
	c->speed = 1;
}

typedef struct { char *p; size_t n, used; } outbuf;

BUST_PRINTF(2, 3)
static void say(outbuf *o, char const *const fmt, ...)
{
	if (o->used >= o->n) {
		return;
	}
	if (o->used) {
		o->p[o->used++] = '\n'; o->p[o->used < o->n ? o->used : o->n - 1] = 0;
		if (o->used >= o->n) {
			return;
		}
	}
	va_list ap;
	va_start(ap, fmt);
	int k = vsnprintf(o->p + o->used, o->n - o->used, fmt, ap);
	va_end(ap);
	if (k > 0) {
		o->used += (size_t)k < o->n - o->used ? (size_t)k : o->n - o->used - 1;
	}
}

static void say_shader(void *const user, bool const ok, char const *line) { say((outbuf *)user, "%s%s", ok ? "" : "warning: ", line); }

/* An on / off argument: 1 on, 0 off, -1 none (flip), -2 not one. */
static void say_finding(void *const user, int const level, char const *line)
{
	say((outbuf *)user, "%s%s", level == BUST_LOG_ERROR ? "error: " : level == BUST_LOG_WARNING ? "warning: " : "", line);
}

bool bust_console_mod_check(char const *path, void (*tell)(void *user, int level, char const *line), void *const user, int *errors)
{
	char dir[1100], err[400] = "";
	snprintf(dir, sizeof dir, "%.1000s", path);
	size_t n = strlen(dir);
	while (n > 1 && dir[n - 1] == '/') {
		dir[--n] = 0;
	}
	if (n > 4 && !strcmp(dir + n - 4, ".zip")) {   /* an archive: checked as it unpacks */
		char out[1100];
		snprintf(out, sizeof out, "%.1000smod-check", bust_state_dir());
		if (!bust_modfiles_unpack(dir, out, err, sizeof err)) {
			if (tell) {
				tell(user, BUST_LOG_ERROR, err);
			}
			if (errors) {
				*errors = 1;
			}
			return false;
		}
		snprintf(dir, sizeof dir, "%s", out);
	}
	bust_mod_report rep;
	bool const ok = bust_mod_check(dir, bust_content_engine_scripts(), &rep, tell, user);
	if (errors) {
		*errors = rep.errors;
	}
	return ok;
}

static int on_off(char const *a)
{
	if (!a || !*a) {
		return -1;
	}
	if (!strcmp(a, "on") || !strcmp(a, "1") || !strcmp(a, "true")) {
		return 1;
	}
	if (!strcmp(a, "off") || !strcmp(a, "0") || !strcmp(a, "false")) {
		return 0;
	}
	return -2;
}

/* A switch the command names: set, flipped, or refused; `shown` is the value as the command reads it (true = on). */
static bool toggle(outbuf *o, char const *name, char const *const arg, bool *shown, bool const inverted)
{
	int const v = on_off(arg);
	if (v == -2) {
		say(o, "%s: on or off", name); return false;
	}
	bool now = inverted ? !*shown : *shown;
	now = v < 0 ? !now : v == 1;
	*shown = inverted ? !now : now;
	say(o, "%s %s", name, now ? "on" : "off");
	return true;
}

static void state(bust_console const *c, outbuf *o)
{
	bust_battle_state const *const b = c->battle;
	if (!b || !c->in_battle) {
		say(o, "not in a battle"); return;
	}
	bust_battle_ctx const *x = &b->ctx;
	say(o, "stage %s (%d)  tick %u  beat %d/%u  phase %d  tier %d%s", bust_stage_code(b->stage), b->stage, b->clock.tick,
		x->beat_counter, b->clock.beats, (int)b->phase, c->stage_tier, c->tier && *c->tier >= 0 ? " (forced)" : "");
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		say(o, "P%d %s (%d)  score %d  gauge %d  level %d  attacks %d  combo %d%s", p + 1, x->moveset[p] >= 0 && x->moveset[p] < BUST_ROSTER_MAX ? bust_roster_codes[x->moveset[p]] : "?", x->moveset[p], x->score[p],
			x->gauge[p], x->ps[p].level, x->ps[p].energy, x->ps[p].combo, p == b->human ? "  (human)" : "");
	}
	say(o, "auto %s  freecam %s  dancers %s%s  hud %s  light %s  shadows %s  fog %s", c->autoplay && *c->autoplay ? "on" : "off",
		c->freecam && *c->freecam ? "on" : "off", c->hide_dancer[0] ? "-1" : "1", c->hide_dancer[1] ? " -2" : " 2",
		c->hide_hud ? "off" : "on", c->no_light ? "off" : "on", c->no_shadow ? "off" : "on", c->no_fog ? "off" : "on");
}

static bool cheat(bust_console *c, outbuf *o, char const *name, char const *const value)
{
	if (!c->mods) {
		say(o, "no save loaded: no cheats"); return false;
	}
	if (!name) {
		for (size_t i = 0; i < BUST_ARRAY_LEN(mod_names); i++) {
			say(o, "%s %d (0..%d)", mod_names[i], bust_mods_get(c->mods, mod_names[i]), bust_mods_count(mod_names[i]) - 1);
		}
		return true;
	}
	if (!bust_mods_count(name)) {
		say(o, "cheat: no %s (cheat lists them)", name); return false;
	}
	if (value) {
		char *end;
		long const v = strtol(value, &end, 0);
		if (*end || !bust_mods_set(c->mods, name, (int)v)) {
			say(o, "cheat: %s takes 0..%d", name, bust_mods_count(name) - 1); return false;
		}
		bust_battle_set_mods(c->mods);
	}
	say(o, "%s %d", name, bust_mods_get(c->mods, name));
	return true;
}

static bool run_lua(bust_console *c, outbuf *o, char const *chunk)
{
	lua_State *const L = c->lua;
	if (!L) {
		say(o, "no Lua state"); return false;
	}
	int const top = lua_gettop(L);
	bool ok = true;
	if (luaL_loadstring(L, chunk) != LUA_OK || lua_pcall(L, 0, LUA_MULTRET, 0) != LUA_OK) {
		say(o, "error: %s", lua_tostring(L, -1));
		ok = false;
	} else if (lua_gettop(L) == top) {
		say(o, "(no results)");
	} else {
		char line[BUST_CONSOLE_LINE * 2];
		size_t n = 0;
		line[0] = 0;
		for (int i = top + 1; i <= lua_gettop(L); i++) {
			if (n >= sizeof line - 1) {
				break;
			}
			char const *v = luaL_tolstring(L, i, NULL);
			n += (size_t)snprintf(line + n, sizeof line - n, "%s%s", i > top + 1 ? "\t" : "", v);
			lua_pop(L, 1);
		}
		say(o, "%s", line);
	}
	lua_settop(L, top);
	return ok;
}

bool bust_console_ab(bust_console *const c, char *const out, size_t const n)
{
	if (n) {
		out[0] = 0;
	}
	if (!c || !c->settings) {
		snprintf(out, n, "ab: no settings"); return false;
	}
	char now[160] = "";
	if (!c->ab_row[0]) {
		snprintf(out, n, "ab: no row set yet (system ROW VALUE first)"); return false;
	}
	bust_settings_console(c->settings, c->ab_row, NULL, now, sizeof now);
	char const *const sp = strchr(now, ' ');
	char was[96];
	snprintf(was, sizeof was, "%s", sp ? sp + 1 : "");
	int const r = bust_settings_console(c->settings, c->ab_row, c->ab_other, out, n);
	if (r < 0) {
		return false;
	}
	snprintf(c->ab_other, sizeof c->ab_other, "%s", was);
	return true;
}

bool bust_console_exec(bust_console *c, char const *line, char *const out, size_t const out_size)
{
	outbuf o = { out, out_size, 0 };
	if (out_size) {
		out[0] = 0;
	}
	char buf[512];
	snprintf(buf, sizeof buf, "%s", line ? line : "");
	char *s = buf;
	while (*s == ' ' || *s == '\t') {
		s++;
	}
	size_t l = strlen(s);
	while (l && (s[l - 1] == ' ' || s[l - 1] == '\t' || s[l - 1] == '\r' || s[l - 1] == '\n')) {
		s[--l] = 0;
	}
	if (!*s) {
		return true;
	}
	if (!strncmp(s, "lua ", 4)) {
		return run_lua(c, &o, s + 4);
	}
	char *argv[12] = { 0 };
	int argc = 0;
	char *save = NULL;
	for (char *t = bust_strtok(s, " \t", &save); t; t = bust_strtok(NULL, " \t", &save)) {
		if (argc >= 12) {
			break;
		}
		argv[argc++] = t;
	}
	char const *cmd = argv[0], *a1 = argv[1], *a2 = argv[2];

	if (!strcmp(cmd, "help")) {
		if (a1 && !strcmp(a1, "battle")) {
			say(&o, "in a battle: state | dancers [on|off|1|2] | hud | light | shadows | fog [on|off]");
			say(&o, "auto [on|off|low|good|best] | freecam [on|off] | tier [off|0|1|2] | reset (the switches) | restart (the stage) | end win|lose|fever");
			say(&o, "hold [on|off] (the round stands, the stage goes on) | stage [on|off] | sky ... (KAPO's late sky: sky help)");
			say(&o, "fx 1|2 KIND (an effect on a dancer: 1 the hit's orbit, 2 the rising puffs, 4..8 the bursts)");
		} else if (a1 && !strcmp(a1, "menu")) {
			say(&o, "on any screen: battle [N|CODE] [p1 CODE] [p2 CODE] [single] [announcer on|off]");
			say(&o, "cheat [NAME [VALUE]] | audio [music|sfx|crowd|cue ID] [on|off]");
			say(&o, "system [ROW [VALUE|next|prev]]: OPTIONS > SYSTEM (system lists the rows); for this run only");
			say(&o, "system changes [apply|revert]: keep the run's changes in the settings, or put the saved ones back");
			say(&o, "ab: the row last set by system back to its value before (again: forth)");
		} else {
			say(&o, "help battle | help menu | battle ... (help menu) | audio ... | cheat ... | system ...");
			say(&o, "pause | resume | step [N] | speed [N|max] | live [on|off] | lua CHUNK | errors [on|off] | clear");
			say(&o, "mod list | check PATH | install PATH | pack DIR [ZIP]");
			say(&o, "prof [on|off|reset] (the scripts' cost per module and hook)");
			say(&o, "shaders [reload] (the shader effects; reload reads their files again and compiles the chosen ones anew)");
		}
		return true;
	}
	if (!strcmp(cmd, "shaders")) {   /* the shader effects: listed, or read again from their files */
		if (a1 && !strcmp(a1, "reload")) {
			bust_shaders_reload(say_shader, &o);
		} else if (a1) {
			say(&o, "shaders [reload]"); return false;
		} else {
			bust_shaders_list(say_shader, &o);
		}
		return true;
	}
	if (!strcmp(cmd, "prof")) {
		if (a1 && !strcmp(a1, "on")) {
			bust_script_prof_set(true);
		} else if (a1 && !strcmp(a1, "off")) {
			bust_script_prof_set(false);
		} else if (a1 && !strcmp(a1, "reset")) {
			bust_script_prof_reset();
		}
		static char t[8192];
		bust_script_prof_report(t, sizeof t);
		say(&o, "script profile %s", bust_script_prof_on() ? "on" : "off (prof on)");
		say(&o, "%s", t);
		return true;
	}
	/* the battle's commands refuse elsewhere (they flipped the battle's switches in the menus) */
	static char const *const battle_only[] = { "state", "dancers", "hud", "light", "shadows", "fog", "auto", "freecam", "tier", "level", "reset", "restart", "end", "sky", "hold", "stage", "fx" };
	for (size_t i = 0; i < BUST_ARRAY_LEN(battle_only); i++) {
		if (!strcmp(cmd, battle_only[i]) && !c->in_battle) {
			say(&o, "%s: only in a battle (help battle)", cmd); return false;
		}
	}
	if (!strcmp(cmd, "battle")) {
		memset(&c->want_battle, 0, sizeof c->want_battle);
		c->want_battle.stage = c->want_battle.p1 = c->want_battle.p2 = c->want_battle.announcer = -1;
		int i = 1;
		while (i < argc) {
			char const *t = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
			if (!strcmp(t, "single")) {
				c->want_battle.single = true;
			} else if (!strcmp(t, "tutorial")) {
				c->want_battle.tutorial = true;
			} else if ((!strcmp(t, "p1") || !strcmp(t, "p2")) && v) {
				char code[16];
				snprintf(code, sizeof code, "%s", v);
				for (char *q = code; *q; q++) {
					*q = (char)toupper((unsigned char)*q);
				}
				int id = bust_roster_id(code);
				if (id < 0) {
					say(&o, "battle: no dancer %s", v); return false;
				}
				*(t[1] == '1' ? &c->want_battle.p1 : &c->want_battle.p2) = id;
				i++;
			} else if (!strcmp(t, "announcer") && v) {
				int a = on_off(v);
				if (a < 0) {
					say(&o, "battle: announcer on or off"); return false;
				}
				c->want_battle.announcer = a;
				i++;
			} else if (isdigit((unsigned char)t[0])) {
				int n = atoi(t);
				if (n < 1 || n > 12) {
					say(&o, "battle: stage 1..12 of the run"); return false;
				}
				c->want_battle.number = n;
			} else {
				char code[16];
				snprintf(code, sizeof code, "%s", t);
				for (char *q = code; *q; q++) {
					*q = (char)toupper((unsigned char)*q);
				}
				int const st = bust_chart_stage_of(code);
				if (st < 0) {
					say(&o, "battle: no stage %s", t); return false;
				}
				c->want_battle.stage = st;
			}
			i++;
		}
		c->want_battle.on = true;
		say(&o, "battle: starting");
		return true;
	}
	if (!strcmp(cmd, "end")) {
		if (!a1 || (strcmp(a1, "win") && strcmp(a1, "lose") && strcmp(a1, "fever"))) {
			say(&o, "end: win, lose or fever"); return false;
		}
		c->want_end = a1[0] == 'w' ? 1 : a1[0] == 'l' ? 2 : 3;   /* fever: a win at level 6, Fever Time follows */
		say(&o, "ending the battle: %s", a1);
		return true;
	}
	if (!strcmp(cmd, "audio")) {
		if (!a1) {
			say(&o, "music %s  sfx %s  crowd %s", c->mute_music ? "off" : "on", c->mute_sfx ? "off" : "on", c->mute_crowd ? "off" : "on");
			return true;
		}
		if (!strcmp(a1, "music")) {
			return toggle(&o, "music", a2, &c->mute_music, true);
		}
		if (!strcmp(a1, "sfx")) {
			return toggle(&o, "sfx", a2, &c->mute_sfx, true);
		}
		if (!strcmp(a1, "crowd")) {
			bool r = toggle(&o, "crowd", a2, &c->mute_crowd, true);
			bust_sfx_mute_cue(BUST_AMBIENCE_CUE_L, c->mute_crowd);
			bust_sfx_mute_cue(BUST_AMBIENCE_CUE_R, c->mute_crowd);
			return r;
		}
		if (!strcmp(a1, "cue") && a2) {
			char *end;
			long id = strtol(a2, &end, 0);
			if (*end || id < 0 || id > 0xffff) {
				say(&o, "audio cue: an id (0x15)"); return false;
			}
			bool muted = bust_sfx_cue_muted((u16)id);
			if (!toggle(&o, "cue", argv[3], &muted, true)) {
				return false;
			}
			bust_sfx_mute_cue((u16)id, muted);
			return true;
		}
		say(&o, "audio: music, sfx, crowd or cue ID");
		return false;
	}
	if (!strcmp(cmd, "state")) {
		state(c, &o); return true;
	}
	if (!strcmp(cmd, "dancers")) {
		if (a1 && (!strcmp(a1, "1") || !strcmp(a1, "2"))) {
			int p = a1[0] - '1';
			c->hide_dancer[p] = !c->hide_dancer[p];
			say(&o, "dancer %d %s", p + 1, c->hide_dancer[p] ? "hidden" : "shown");
			return true;
		}
		int const v = on_off(a1);
		if (v == -2) {
			say(&o, "dancers: on, off, 1 or 2"); return false;
		}
		bool show = v < 0 ? (c->hide_dancer[0] || c->hide_dancer[1]) : v == 1;
		c->hide_dancer[0] = c->hide_dancer[1] = !show;
		say(&o, "dancers %s", show ? "on" : "off");
		return true;
	}
	if (!strcmp(cmd, "hud")) {
		return toggle(&o, "hud", a1, &c->hide_hud, true);
	}
	if (!strcmp(cmd, "light")) {
		return toggle(&o, "light", a1, &c->no_light, true);
	}
	if (!strcmp(cmd, "shadows")) {
		return toggle(&o, "shadows", a1, &c->no_shadow, true);
	}
	if (!strcmp(cmd, "fog")) {
		return toggle(&o, "fog", a1, &c->no_fog, true);
	}
	if (!strcmp(cmd, "auto") && a1 && c->auto_level && (!strcmp(a1, "low") || !strcmp(a1, "good") || !strcmp(a1, "best"))) {
		*c->auto_level = a1[0] == 'l' ? BUST_AUTO_LOW : a1[0] == 'g' ? BUST_AUTO_GOOD : BUST_AUTO_BEST;
		if (c->autoplay) {
			*c->autoplay = true;
		}
		say(&o, "auto on (%s)", a1);
		return true;
	}
	if (!strcmp(cmd, "auto") || !strcmp(cmd, "freecam")) {
		bool *f = cmd[0] == 'a' ? c->autoplay : c->freecam;
		if (!f) {
			say(&o, "%s: not available here", cmd); return false;
		}
		return toggle(&o, cmd, a1, f, false);
	}
	if (!strcmp(cmd, "level")) {
		/* the human's level: the gauge set to that level's threshold */
		if (!c->battle || !c->battle->rules || !a1 || a1[0] < '0' || a1[0] > '6' || a1[1]) {
			say(&o, "level: 0 to 6, in a battle"); return false;
		}
		bust_battle_ctx *const x = &c->battle->ctx;
		int const p = c->battle->human;
		x->gauge[p] = x->data->level_thresh[a1[0] - '0'];
		bust_refresh_level(x, p);
		say(&o, "level %d", x->ps[p].level);
		return true;
	}
	if (!strcmp(cmd, "tier")) {
		if (!c->tier) {
			say(&o, "tier: not available here"); return false;
		}
		if (a1) {
			if (!strcmp(a1, "off")) {
				*c->tier = -1;
			} else if (a1[0] >= '0' && a1[0] <= '2' && !a1[1]) {
				*c->tier = a1[0] - '0';
			} else {
				say(&o, "tier: off, 0, 1 or 2"); return false;
			}
		}
		if (*c->tier < 0) {
			say(&o, "tier off (by the score)");
		} else {
			say(&o, "tier %d", *c->tier);
		}
		return true;
	}
	if (!strcmp(cmd, "fx")) {   /* an effect on a dancer, as the rules start it (the hit's orbit is kind 1) */
		int const side = a1 ? atoi(a1) : 0, kind = a2 ? (int)strtol(a2, NULL, 0) : 0;
		if (!c->battle || side < 1 || side > BUST_BATTLE_PLAYERS || !((kind >= 1 && kind <= 8) || kind == 0x66)) {
			say(&o, "fx 1|2 KIND (1 the hit's orbit, 2 the rising puffs, 4..8 the bursts, 0x66)");
			return false;
		}
		bust_battle_fx_start(c->battle, side - 1, kind);
		say(&o, "effect %d on player %d", kind, side);
		return true;
	}
	if (!strcmp(cmd, "hold")) {
		return toggle(&o, "hold", a1, &c->hold, false);
	}
	if (!strcmp(cmd, "stage")) {
		return toggle(&o, "stage", a1, &c->hide_stage, true);
	}
	if (!strcmp(cmd, "live")) {
		return toggle(&o, "live", a1, &c->live, false);
	}
	if (!strcmp(cmd, "sky")) {   /* KAPO's late sky, part by part (scripts/stages/horizon/kapo_sky.lua M.console) */
		if (a1 && !strcmp(a1, "interleave")) {
			int const v = on_off(a2);
			if (v == -2) {
				say(&o, "sky interleave: on or off"); return false;
			}
			bust_scene_pano_interleave = v < 0 ? !bust_scene_pano_interleave : v == 1;
			say(&o, "interleave %s", bust_scene_pano_interleave ? "on (strip by strip across the halves: the default)" : "off (half by half: far strips over near ones in the overhang)");
			return true;
		}
		if (a1 && !strcmp(a1, "halves")) {
			if (a2 && !strcmp(a2, "flip")) {
				bust_scene_pano_halves_flip = true;
			} else if (a2 && !strcmp(a2, "orig")) {
				bust_scene_pano_halves_flip = false;
			} else if (!a2) {
				bust_scene_pano_halves_flip = !bust_scene_pano_halves_flip;
			} else {
				say(&o, "sky halves: orig or flip"); return false;
			}
			say(&o, "halves %s", bust_scene_pano_halves_flip ? "flip (first to last: each half over the one after it)" : "orig (last to first)");
			return true;
		}
		char chunk[400], rest[256];
		size_t n = 0;
		rest[0] = 0;
		for (int i = 1; i < argc; i++) {
			if (n >= sizeof rest - 1) {
				break;
			}
			n += (size_t)snprintf(rest + n, sizeof rest - n, "%s%s", i > 1 ? " " : "", argv[i]);
		}
		for (char *q = rest; *q; q++) {
			if (!isalnum((unsigned char)*q) && *q != ' ') {
				*q = ' ';   /* words and numbers only */
			}
		}
		snprintf(chunk, sizeof chunk, "return require('stages.horizon.kapo_sky').console('%s')", strcmp(rest, "help") ? rest : "?");
		bool ok = run_lua(c, &o, chunk);
		if (ok && (!a1 || strcmp(a1, "help"))) {
			say(&o, "halves %s  interleave %s", bust_scene_pano_halves_flip ? "flip" : "orig", bust_scene_pano_interleave ? "on" : "off");
		}
		return ok;
	}
	if (!strcmp(cmd, "cheat")) {
		return cheat(c, &o, a1, a2);
	}
	if (!strcmp(cmd, "ab")) {
		char ans[160];
		bool const ok = bust_console_ab(c, ans, sizeof ans);
		say(&o, "%s", ans);
		return ok;
	}
	if (!strcmp(cmd, "system")) {   /* OPTIONS > SYSTEM's rows on the live settings, as APPLY would */
		char ans[2048], before[160] = "";
		if (a1 && a2 && strcmp(a1, "changes")) {
			bust_settings_console(c->settings, a1, NULL, before, sizeof before);   /* "row value": A/B's other value */
		}
		int r = bust_settings_console(c->settings, a1, a2, ans, sizeof ans);
		char const *const sp = strchr(before, ' ');
		if (r == 1 && sp && sp > before && (size_t)(sp - before) < sizeof c->ab_row) {
			snprintf(c->ab_row, sizeof c->ab_row, "%.*s", (int)(sp - before), before);
			snprintf(c->ab_other, sizeof c->ab_other, "%s", sp + 1);
		}
		char *row = ans;
		while (row && *row) {
			char *nl = strchr(row, '\n');
			if (nl) {
				*nl++ = 0;
			}
			say(&o, "%s", row);
			row = nl;
		}
		return r >= 0;
	}
	if (!strcmp(cmd, "pause")) {
		c->want_pause = 1; say(&o, "paused"); return true;
	}
	if (!strcmp(cmd, "resume")) {
		c->want_pause = 0; say(&o, "resumed"); return true;
	}
	if (!strcmp(cmd, "step")) {
		int n = a1 ? atoi(a1) : 1;
		if (n < 1 || n > 100000) {
			say(&o, "step: 1..100000 frames"); return false;
		}
		c->want_step = n;
		say(&o, "stepping %d frame%s", n, n == 1 ? "" : "s");
		return true;
	}
	if (!strcmp(cmd, "speed")) {
		if (a1) {
			int const n = !strcmp(a1, "max") ? BUST_SPEED_MAX : atoi(a1);
			if (strcmp(a1, "max") && (n < 1 || n > BUST_SPEED_TOP)) {
				say(&o, "speed: 1..%d or max", BUST_SPEED_TOP); return false;
			}
			c->speed = n;
		}
		if (c->speed == BUST_SPEED_MAX) {
			say(&o, "speed max (a game frame a loop)");
		} else {
			say(&o, "speed %d", c->speed);
		}
		return true;
	}
	if (!strcmp(cmd, "restart")) {
		c->want_reset = true; say(&o, "restart"); return true;
	}
	if (!strcmp(cmd, "reset")) {   /* the console's switches back to their defaults (restart starts the stage over) */
		c->hide_dancer[0] = c->hide_dancer[1] = false;
		c->hide_hud = c->no_light = c->no_shadow = c->no_fog = c->hide_stage = c->hold = false;
		c->speed = 1;
		c->mute_music = c->mute_sfx = c->mute_crowd = false;
		if (c->tier) {
			*c->tier = -1;
		}
		if (c->autoplay) {
			*c->autoplay = false;
		}
		if (c->freecam) {
			*c->freecam = false;
		}
		bust_scene_pano_halves_flip = false;
		bust_scene_pano_interleave = true;
		if (c->lua) {
			lua_State *const L = c->lua;
			int const top = lua_gettop(L);
			if (luaL_loadstring(L, "local ok, m = pcall(require, 'stages.horizon.kapo_sky') if ok and m.console then m.console('reset') m.console('auto') end") == LUA_OK) {
				lua_pcall(L, 0, 0, 0);
			}
			lua_settop(L, top);
		}
		say(&o, "reset: dancers, hud, light, shadows, fog, stage, hold, audio, tier, auto, freecam and sky as at the start");
		return true;
	}
	if (!strcmp(cmd, "mod")) {
		char const *const rest = line ? strstr(line, a1 ? a1 : "") : NULL;   /* the path may hold spaces: the line's rest */
		char const *path = a1 && rest ? rest + strlen(a1) : "";
		while (*path == ' ') {
			path++;
		}
		if (!a1 || !strcmp(a1, "list")) {
			if (!bust_modfiles_count()) {
				say(&o, "no mods (%s)", bust_modfiles_root());
			}
			for (int i = 0; i < bust_modfiles_count(); i++) {
				bust_mod_info const *in = bust_modfiles_info(i);
				say(&o, "%s%s%s%s%s", bust_modfiles_name(i), in->author[0] ? " by " : "", in->author, in->license[0] ? ", " : "", in->license);
				for (int k = 0; k < in->credit_count; k++) {
					say(&o, "  %s: %s%s%s", in->credit[k].what, in->credit[k].who, in->credit[k].license[0] ? ", " : "", in->credit[k].license);
				}
			}
			return true;
		}
		if (!*path) {
			say(&o, "mod list | check PATH | install PATH | pack DIR [ZIP]"); return false;
		}
		char err[400] = "", name[128] = "";
		if (!strcmp(a1, "check")) {
			int errors = 0;
			bool const is_mod = bust_console_mod_check(path, say_finding, &o, &errors);
			return is_mod && !errors;
		}
		if (!strcmp(a1, "install")) {
			if (!bust_mod_install(path, bust_modfiles_root(), name, sizeof name, err, sizeof err)) {
				say(&o, "mod: %s", err); return false;
			}
			say(&o, "installed %s into %s", name, bust_modfiles_root());
			c->want_mods = true;
			return true;
		}
		if (!strcmp(a1, "pack")) {
			char dir[1024], zip[1100];
			snprintf(dir, sizeof dir, "%s", argv[2] ? argv[2] : "");
			if (argv[3]) {
				snprintf(zip, sizeof zip, "%s", argv[3]);
			} else {
				snprintf(zip, sizeof zip, "%.1000s.zip", dir);
			}
			int const n = bust_mod_pack(dir, zip, err, sizeof err);
			if (n < 0) {
				say(&o, "mod: %s", err); return false;
			}
			say(&o, "packed %d files into %s", n, zip);
			return true;
		}
		say(&o, "mod list | check PATH | install PATH | pack DIR [ZIP]");
		return false;
	}
	if (!strcmp(cmd, "errors")) {
		if (!c->error_line) {
			say(&o, "errors: not available"); return false;
		}
		return toggle(&o, "errors", a1, c->error_line, false);
	}
	if (!strcmp(cmd, "clear")) {
		c->log_count = 0; c->scroll = 0; c->serial++; return true;
	}
	say(&o, "unknown command: %s (help)", cmd);
	return false;
}

static void log_line(bust_console *const c, char const *t)
{
	c->serial++;
	if (c->log_count == BUST_CONSOLE_LOG) {
		memmove(c->log, c->log + 1, sizeof c->log[0] * (BUST_CONSOLE_LOG - 1));
		c->log_count--;
	}
	size_t n = strlen(t);
	if (n >= BUST_CONSOLE_LINE) {
		n = BUST_CONSOLE_LINE - 1;   /* a long answer is cut at the line's width */
	}
	memcpy(c->log[c->log_count], t, n);
	c->log[c->log_count++][n] = 0;
}

void bust_console_log(bust_console *const c, char const *const line)
{
	if (line && *line) {
		log_line(c, line);
	}
}

void bust_console_type(bust_console *const c, char const *text)
{
	if (text && *text) {
		c->serial++;
	}
	for (; text && *text; text++) {
		if (*text >= 0x20 && *text < 0x7f && c->len < BUST_CONSOLE_LINE - 1) {
			c->input[c->len++] = *text;
		}
	}
	c->input[c->len] = 0;
}

/* Runs a line and logs it with its answer under `mark` ("> " typed, "net> " from the socket). */
static void run_logged(bust_console *const c, char const *const line, char const *const mark, char *const out, size_t const out_size)
{
	char shown[BUST_CONSOLE_LINE + 8];
	snprintf(shown, sizeof shown, "%s%s", mark, line);
	bool const clearing = !strcmp(line, "clear");
	if (!clearing) {
		log_line(c, shown);
	}
	bust_console_exec(c, line, out, out_size);
	for (char const *p = out; *p;) {
		char *const nl = strchr(p, '\n');
		if (nl) {
			*nl = 0;
		}
		log_line(c, p);
		if (!nl) {
			break;
		}
		*nl = '\n';
		p = nl + 1;
	}
	c->scroll = 0;
}

void bust_console_remote(bust_console *const c, char const *line, char *const out, size_t const out_size)
{
	char buf[BUST_CONSOLE_LINE];
	snprintf(buf, sizeof buf, "%s", line ? line : "");
	size_t l = strlen(buf);
	while (l && (buf[l - 1] == '\r' || buf[l - 1] == '\n' || buf[l - 1] == ' ')) {
		buf[--l] = 0;
	}
	run_logged(c, buf, "net> ", out, out_size);
}

void bust_console_scroll(bust_console *const c, int const rows)
{
	c->serial++;
	c->scroll += rows;
	if (c->scroll > c->log_count - 1) {
		c->scroll = c->log_count - 1;
	}
	if (c->scroll < 0) {
		c->scroll = 0;
	}
}
/* A line onto the history, the oldest dropped when it is full; a repeat of the line before is not added. True when added. */
static bool history_push(bust_console *const c, char const *line)
{
	if (c->history_count && !strcmp(c->history[c->history_count - 1], line)) {
		return false;
	}
	if (c->history_count == BUST_CONSOLE_HISTORY) {
		memmove(c->history, c->history + 1, sizeof c->history[0] * (BUST_CONSOLE_HISTORY - 1));
		c->history_count--;
	}
	snprintf(c->history[c->history_count++], BUST_CONSOLE_LINE, "%s", line);
	return true;
}


void bust_console_key(bust_console *const c, bool const enter, bool const backspace, bool const up, bool const down)
{
	if (enter || backspace || up || down) {
		c->serial++;
	}
	if (backspace && c->len > 0) {
		c->input[--c->len] = 0;
	}
	if ((up || down) && c->history_count) {
		c->history_at += up ? -1 : 1;
		if (c->history_at < 0) {
			c->history_at = 0;
		}
		if (c->history_at >= c->history_count) {
			c->history_at = c->history_count; c->len = 0; c->input[0] = 0;
		} else {
			snprintf(c->input, sizeof c->input, "%s", c->history[c->history_at]); c->len = (int)strlen(c->input);
		}
	}
	if (!enter) {
		return;
	}
	/* a line the same as the one before it is not kept again (`a`, `b`, `a` is three lines; `a`, `a` one) */
	if (c->len && history_push(c, c->input)) {
		if (c->history_path[0]) {
			FILE *f = fopen(c->history_path, "a");
			if (f) {
				fprintf(f, "%s\n", c->input); fclose(f);
			}
		}
	}
	c->history_at = c->history_count;
	char out[1024];
	run_logged(c, c->input, "> ", out, sizeof out);
	c->len = 0;
	c->input[0] = 0;
}

bust_console_geom bust_console_geometry(int const w, int const h)
{
	bust_console_geom g;
	int const side = w < h ? w : h;   /* the shorter side: an upright phone's text as large as held across, not by its height */
	g.scale = side >= 256 ? side / 256 : 1;
	g.band_h = h / 2;
	g.margin = 4 * g.scale;
	g.row_h = 9 * g.scale;
	g.cols = (w - 2 * g.margin) / (6 * g.scale);
	if (g.cols < 1) {
		g.cols = 1;
	}
	/* the rows above the input line: the band less the margins, the input row and the edge */
	g.rows = (g.band_h - 2 * g.margin - g.row_h - 2 * g.scale) / g.row_h;
	if (g.rows < 0) {
		g.rows = 0;
	}
	return g;
}

static void put_text(u32 *const px, int const w, int const h, int x, int y, int s, char const *t, int n, u32 const colour)
{
	for (int i = 0; i < n && t[i]; i++, x += 6 * s) {
		u8 const *g = bust_hud_glyph5x7(t[i]);
		for (int col = 0; col < 5; col++) {
			for (int row = 0; row < 7; row++) {
				if (!(g[col] & (1 << row))) {
					continue;
				}
				for (int dy = 0; dy < s; dy++) {
					int const yy = y + row * s + dy;
					if (yy < 0 || yy >= h) {
						continue;
					}
					for (int dx = 0; dx < s; dx++) {
						int const xx = x + col * s + dx;
						if (xx >= 0 && xx < w) {
							px[(size_t)yy * w + xx] = colour;
						}
					}
				}
			}
		}
	}
}

/* The rows a log line takes at `cols` columns (an empty line takes one). */
static int wrapped_rows(char const *t, int const cols)
{
	int n = (int)strlen(t);
	return n ? (n + cols - 1) / cols : 1;
}

/* The drop-down's edge line, input line and log on the picture (the band's dimming aside). */
static void console_text(bust_console const *const c, u32 *const px, int const w, int const h)
{
	bust_console_geom const g = bust_console_geometry(w, h);
	for (int y = g.band_h; y < g.band_h + g.scale && y < h; y++) {
		for (int x = 0; x < w; x++) {
			px[(size_t)y * w + x] = 0x00c08030u;
		}
	}
	/* the input line at the band's foot, its cursor after the text; a long line shows its end */
	int const iy = g.band_h - g.margin - g.row_h + g.scale;
	char line[BUST_CONSOLE_LINE + 4];
	snprintf(line, sizeof line, "] %s_", c->input);
	int const ln = (int)strlen(line);
	char const *const shown = ln > g.cols ? line + (ln - g.cols) : line;
	put_text(px, w, h, g.margin, iy, g.scale, shown, g.cols, 0x0080ff80u);
	/* the log upward from the input line, newest lowest, each line wrapped at the columns; scrolled back by whole lines */
	int y = iy - g.row_h - g.scale;
	int const last = c->log_count - 1 - c->scroll;
	if (c->scroll > 0) {
		put_text(px, w, h, g.margin, y, g.scale, "^^^ (Page Down)", g.cols, 0x00808080u);
		y -= g.row_h;
	}
	for (int i = last; i >= 0 && y >= g.margin; i--) {
		char const *t = c->log[i];
		u32 const colour = !strncmp(t, "> ", 2) ? 0x00ffff60u : !strncmp(t, "net> ", 5) ? 0x0060c0ffu : 0x00e0e0e0u;
		int const rows = wrapped_rows(t, g.cols);
		for (int r = rows - 1; r >= 0 && y >= g.margin; r--, y -= g.row_h) {
			put_text(px, w, h, g.margin, y, g.scale, t + (size_t)r * g.cols, g.cols, colour);
		}
	}
}

void bust_console_compose(bust_console const *const c, u32 *const px, int const w, int const h)
{
	if (!px || w < 1 || h < 1) {
		return;
	}
	bust_console_geom const g = bust_console_geometry(w, h);
	/* the band: the picture at a quarter of its brightness with a blue cast, so the game shows through */
	for (int y = 0; y < g.band_h; y++) {
		for (int x = 0; x < w; x++) {
			u32 *const p = &px[(size_t)y * w + x];
			*p = ((*p >> 2) & 0x003f3f3fu) + 0x00080810u;
		}
	}
	console_text(c, px, w, h);
}

bool bust_console_draw(bust_console const *const c, bust_renderer *const r, int const w, int const h)
{
	if (!c || !r || w < 1 || h < 1 || !bust_gfx_screen_begin(r, w, h)) {
		return false;
	}
	/* laid out on a window shrunk by `k` (one font pixel k screen pixels: 4 at 1440 lines, by the shorter side, so an upright
	 * phone's text is as large as held across), the text drawn at that size in a small texture and stretched by k: a
	 * whole-window texture came out at half its size */
	int const side = w < h ? w : h, k = side >= 360 ? side / 360 : 1, lw = w / k, lh = h / k;
	bust_console_geom const g = bust_console_geometry(lw, lh);
	int const th = g.band_h + g.scale < lh ? g.band_h + g.scale : lh;
	static u32 tex, tex_serial;
	static int tex_w, tex_h;
	static bust_renderer const *tex_r;
	if (tex_r != r) {
		tex = 0; tex_r = r;
	}   /* a renderer made again holds none of the old ids */
	if (!tex || tex_serial != c->serial || tex_w != lw || tex_h != th) {
		u32 *const px = bust_calloc((size_t)lw * (size_t)th, sizeof *px);
		u8 *const rgba = bust_alloc((size_t)lw * (size_t)th * 4);
		if (px && rgba) {
			console_text(c, px, lw, th);
			for (size_t i = 0; i < (size_t)lw * (size_t)th; i++) {
				u32 const v = px[i];
				rgba[4 * i] = (u8)(v >> 16); rgba[4 * i + 1] = (u8)(v >> 8); rgba[4 * i + 2] = (u8)v;
				rgba[4 * i + 3] = v ? 255 : 0;   /* alpha 0: the transparent texel; 255: opaque (no STP) */
			}
			bust_texture t;
			memset(&t, 0, sizeof t);
			t.w = (u32)lw; t.h = (u32)th; t.direct = true; t.rgba = rgba;
			if (tex) {
				bust_gfx_free_texture(r, tex);
			}
			tex = bust_gfx_upload_texture(r, &t);   /* the renderer takes the plane */
			if (!tex) {
				bust_free(t.rgba);
			}
			tex_serial = c->serial; tex_w = lw; tex_h = th;
		} else {
			bust_free(rgba);
		}
		bust_free(px);
	}
	f32 const bh = (f32)(g.band_h * k);
	bust_poly p;
	for (int n = 0; n < 2; n++) {   /* a quarter of the picture's brightness: halved twice with black */
		bust_poly_quad(&p, 0, 0, (f32)w, bh);
		bust_poly_flat(&p, 0, 0, 0, 0);
		p.blend = BUST_BLEND_AVG;
		bust_gfx_submit(r, &p);
	}
	bust_poly_quad(&p, 0, 0, (f32)w, bh);   /* the blue cast */
	bust_poly_flat(&p, 8, 8, 16, 0);
	p.blend = BUST_BLEND_ADDITIVE;
	bust_gfx_submit(r, &p);
	if (tex) {
		bust_poly_quad(&p, 0, 0, (f32)(lw * k), (f32)(th * k));
		bust_poly_window(&p, tex, 0, 0, 0, (f32)lw, (f32)th);
		bust_gfx_submit(r, &p);
		if (lw * k < w) {   /* the edge line on to the window's right edge (the width's remainder past lw * k) */
			bust_poly_quad(&p, (f32)(lw * k), bh, (f32)w, bh + (f32)(g.scale * k));
			bust_poly_flat(&p, 0xc0, 0x80, 0x30, 0);
			bust_gfx_submit(r, &p);
		}
	}
	bust_gfx_screen_end(r);
	return true;
}

/* Completion (Tab): the candidates for word `k` of the line, after the words before it. */
enum { COMPLETE_MAX = 96 };
static int complete_candidates(bust_console const *c, char **w, int k, char (*out)[48])
{
	int n = 0;
#define ADD(s) do { if (n < COMPLETE_MAX) snprintf(out[n++], 48, "%s", (s)); } while (0)
	static char const *const commands[] = { "help", "battle", "end", "audio", "system", "ab", "cheat", "state", "dancers", "hud",
		"light", "shadows", "fog", "auto", "freecam", "tier", "level", "reset", "restart", "pause", "resume", "step", "speed", "lua", "mod", "errors", "clear", "sky", "hold", "live", "stage", "prof", "fx", "shaders" };
	static char const *const on_off[] = { "on", "off" };
	if (k == 0) {
		for (size_t i = 0; i < BUST_ARRAY_LEN(commands); i++) {
			ADD(commands[i]);
		}
		return n;
	}
	char const *const cmd = w[0];
	if (!strcmp(cmd, "system")) {
		if (k == 1) {
			n = bust_settings_console_names(c->settings, NULL, out, COMPLETE_MAX);
			if (n < COMPLETE_MAX) {
				ADD("changes");
			}
			return n;
		}
		if (k == 2 && !strcmp(w[1], "changes")) {
			ADD("apply"); ADD("revert"); return n;
		}
		if (k == 2) {
			return bust_settings_console_names(c->settings, w[1], out, COMPLETE_MAX);
		}
		return 0;
	}
	if (!strcmp(cmd, "cheat")) {
		if (k == 1) {
			for (size_t i = 0; i < BUST_ARRAY_LEN(mod_names); i++) {
				ADD(mod_names[i]);
			}
		} else if (k == 2) {
			char v[8];
			for (int i = 0; i < bust_mods_count(w[1]) && i < 16; i++) {
				snprintf(v, sizeof v, "%d", i); ADD(v);
			}
		}
		return n;
	}
	if (k == 1) {
		static struct { char const *cmd, *args; } const one[] = {
			{ "help", "battle menu" }, { "end", "win lose fever" }, { "audio", "music sfx crowd cue" },
			{ "dancers", "on off 1 2" }, { "auto", "on off low good best" }, { "tier", "off 0 1 2" }, { "level", "0 1 2 3 4 5 6" },
			{ "mod", "list check install pack" }, { "battle", "single p1 p2 announcer" },
			{ "hud", "on off" }, { "light", "on off" }, { "shadows", "on off" }, { "fog", "on off" }, { "freecam", "on off" },
			{ "errors", "on off" }, { "sky", "early late auto 0 1 2 3 4 5 6 only all gradient order halves interleave reset help" }, { "hold", "on off" }, { "stage", "on off" }, { "live", "on off" }, { "prof", "on off reset" }, { "speed", "1 2 4 8 16 max" }, { "shaders", "reload" } };
		for (size_t i = 0; i < BUST_ARRAY_LEN(one); i++) {
			if (strcmp(one[i].cmd, cmd)) {
				continue;
			}
			char buf[96];
			snprintf(buf, sizeof buf, "%s", one[i].args);
			char *save = NULL;
			for (char *t = bust_strtok(buf, " ", &save); t; t = bust_strtok(NULL, " ", &save)) {
				ADD(t);
			}
		}
		return n;
	}
	if (k == 2 && !strcmp(cmd, "audio") && strcmp(w[1], "cue")) {
		for (size_t i = 0; i < 2; i++) {
			ADD(on_off[i]);
		}
		return n;
	}
	if (!strcmp(cmd, "battle") && !strcmp(w[k - 1], "announcer")) {
		for (size_t i = 0; i < 2; i++) {
			ADD(on_off[i]);
		}
		return n;
	}
#undef ADD
	return n;
}

void bust_console_complete(bust_console *c)
{
	c->serial++;
	bool const again = c->tab_serial == c->serial - 1 && c->tab_listed == false && c->tab_ambiguous;
	/* the words before the cursor's (the line's end); the last one is being typed (empty after a space) */
	char line[BUST_CONSOLE_LINE];
	snprintf(line, sizeof line, "%s", c->input);
	char *w[12] = { 0 };
	int k = 0;
	bool const fresh = c->len == 0 || c->input[c->len - 1] == ' ';
	char *save = NULL;
	for (char *t = bust_strtok(line, " ", &save); t; t = bust_strtok(NULL, " ", &save)) {
		if (k >= 12) {
			break;
		}
		w[k++] = t;
	}
	char const *const part = fresh ? "" : (k ? w[k - 1] : "");
	int const at = fresh ? k : k - 1;
	if (at < 0 || at >= 11) {
		return;
	}
	static char cand[COMPLETE_MAX][48];
	int const nc = complete_candidates(c, w, at, cand);
	size_t const pl = strlen(part);
	int m = 0, first = -1;
	size_t common = 0;
	for (int i = 0; i < nc; i++) {
		if (strncmp(cand[i], part, pl)) {
			continue;
		}
		if (first < 0) {
			first = i; common = strlen(cand[i]);
		} else {
			size_t j = 0;
			while (j < common && cand[i][j] == cand[first][j]) {
				j++;
			}
			common = j;
		}
		m++;
	}
	c->tab_ambiguous = m > 1;
	c->tab_listed = false;
	if (m == 0) {
		c->tab_serial = c->serial; return;
	}
	/* the word grown to what the candidates share (the whole of the only one, and a space after it) */
	if (common > pl || m == 1) {
		int const keep = c->len - (int)pl;
		char add[64];
		snprintf(add, sizeof add, "%.*s%s", (int)common, cand[first], m == 1 ? " " : "");
		snprintf(c->input + keep, sizeof c->input - (size_t)keep, "%s", add);
		c->len = (int)strlen(c->input);
		c->tab_serial = c->serial;
		return;
	}
	if (again) {   /* a second Tab with nothing grown: the choices into the log, as a shell lists them */
		char row[BUST_CONSOLE_LINE];
		size_t o = 0;
		row[0] = 0;
		for (int i = 0; i < nc; i++) {
			if (strncmp(cand[i], part, pl)) {
				continue;
			}
			size_t l = strlen(cand[i]);
			if (o && o + l + 2 >= 80) {
				log_line(c, row); o = 0; row[0] = 0;
			}
			o += (size_t)snprintf(row + o, sizeof row - o, "%s%s", o ? "  " : "", cand[i]);
		}
		if (o) {
			log_line(c, row);
		}
		c->scroll = 0;
		c->tab_listed = true;
	}
	c->tab_serial = c->serial;
}

void bust_console_history_file(bust_console *const c, char const *const path)
{
	c->history_path[0] = 0;
	if (!path || !*path) {
		return;
	}
	snprintf(c->history_path, sizeof c->history_path, "%s", path);
	FILE *f = fopen(path, "r");
	if (!f) {
		return;
	}
	char line[BUST_CONSOLE_LINE + 2];
	c->history_count = 0;
	while (fgets(line, sizeof line, f)) {
		size_t l = strlen(line);
		while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) {
			line[--l] = 0;
		}
		if (l) {
			history_push(c, line);
		}
	}
	fclose(f);
	c->history_at = c->history_count;
	/* the file cut back to what is kept */
	f = fopen(path, "w");
	if (f) {
		for (int i = 0; i < c->history_count; i++) {
			fprintf(f, "%s\n", c->history[i]);
		}
		fclose(f);
	}
}
