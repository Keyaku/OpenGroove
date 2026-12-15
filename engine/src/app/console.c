/* console.c — the debug console (console.h). */
#include "console.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../format/font.h"
#include "../format/sfx.h"
#include "../format/texture.h"
#include "../game/ambience.h"
#include "../game/chart.h"
#include "../game/roster.h"
#include "../gfx/gfx.h"
#include "../gfx/upscale.h"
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
	c->up_dancers = BUST_UPSCALE_DANCERS;
	c->up_text = BUST_UPSCALE_CONTOUR;
	c->cols = 84;
	c->rows = 12;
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
	if (!c->ab_row[0]) {   /* nothing set through the console yet: TEXTURE UPSCALING, OFF against AUTO */
		snprintf(c->ab_row, sizeof c->ab_row, "texture_upscaling");
		snprintf(c->ab_other, sizeof c->ab_other, "%s", bust_settings_tex_upscale(c->settings) == BUST_TEX_UPSCALE_OFF ? "auto" : "off");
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
			say(&o, "upscale method adaptive|edge|scale|mmpx|smooth|contour|next|prev (TEXTURE UPSCALING's method: ADAPTIVE is the game's, the others to compare)");
			say(&o, "upscale dancers off|2|3|4 | upscale detail whole|soft (ADAPTIVE: the most the dancers' textures, CONTOUR's, are scaled by; specks and dither unblended)");
			say(&o, "system [ROW [VALUE|next|prev]]: OPTIONS > SYSTEM (system lists the rows); for this run only");
			say(&o, "system changes [apply|revert]: keep the run's changes in the settings, or put the saved ones back");
			say(&o, "ab: the row last set by system back to its value before (again: forth); none yet: texture_upscaling off / auto");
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
	if (!strcmp(cmd, "upscale")) {   /* TEXTURE UPSCALING's method and ADAPTIVE's two choices, for this run */
		if (a1 && !strcmp(a1, "method") && a2) {
			int m = -1;
			if (!strcmp(a2, "next") || !strcmp(a2, "prev")) {
				m = (c->up_method + (a2[0] == 'n' ? 1 : BUST_UPSCALE_METHODS - 1)) % BUST_UPSCALE_METHODS;
			}
			for (int i = 0; i < BUST_UPSCALE_METHODS && m < 0; i++) {   /* a name, in either case */
				char const *const name = bust_upscale_name(i);
				size_t k = 0;
				while (name[k] && toupper((unsigned char)a2[k]) == name[k]) {
					k++;
				}
				m = !name[k] && !a2[k] ? i : m;
			}
			if (m < 0) {
				say(&o, "upscale method: adaptive, edge, scale, mmpx, smooth, contour, next or prev"); return false;
			}
			c->up_method = m;
			say(&o, "upscale method %s", bust_upscale_name(m));
			return true;
		}
		if (a1 && !strcmp(a1, "dancers") && a2 && (!strcmp(a2, "off") || (a2[0] >= '0' && a2[0] <= '4' && !a2[1]))) {
			c->up_dancers = a2[0] == 'o' || a2[0] == '0' ? 1 : a2[0] - '0';   /* off, 0 and 1: as they are */
			say(&o, c->up_dancers > 1 ? "upscale dancers %d" : "upscale dancers off", c->up_dancers);
			return true;
		}
		if (a1 && !strcmp(a1, "detail") && a2 && (!strcmp(a2, "whole") || !strcmp(a2, "soft"))) {
			c->up_whole = !strcmp(a2, "whole");
			say(&o, "upscale detail %s", a2);
			return true;
		}
		if (a1 && !strcmp(a1, "text") && a2) {   /* the lettering's method, or off */
			int m = !strcmp(a2, "off") ? -1 : -2;
			for (int i = 0; i < BUST_UPSCALE_METHODS && m == -2; i++) {
				char const *const name = bust_upscale_name(i);
				size_t k = 0;
				while (name[k] && toupper((unsigned char)a2[k]) == name[k]) {
					k++;
				}
				m = !name[k] && !a2[k] ? i : m;
			}
			if (m == -2) {
				say(&o, "upscale text: off, adaptive, edge, scale, mmpx, smooth or contour"); return false;
			}
			c->up_text = m;
			say(&o, "upscale text %s", m < 0 ? "off" : bust_upscale_name(m));
			return true;
		}
		char now[8];
		snprintf(now, sizeof now, c->up_dancers > 1 ? "%d" : "off", c->up_dancers);
		say(&o, "upscale method NAME|next|prev | upscale dancers off|2|3|4 | upscale detail whole|soft | upscale text NAME|off (now: method %s, dancers %s, detail %s, text %s)",
			bust_upscale_name(c->up_method), now, c->up_whole ? "whole" : "soft", c->up_text < 0 ? "off" : bust_upscale_name(c->up_text));
		return a1 == NULL;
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
		c->log_count = 0; c->scroll = 0; c->picked = false; c->serial++; return true;
	}
	say(&o, "unknown command: %s (help)", cmd);
	return false;
}

/* What the box shows changed: it is painted again. */
static void changed(bust_console *const c) { c->serial++; }

static void log_line(bust_console *const c, char const *t)
{
	changed(c);
	c->picked = false;   /* a selection's lines move as the log does */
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

/* The rows a log line takes at `cols` columns (an empty line takes one). */
static int wrapped_rows(char const *t, int const cols)
{
	int n = (int)strlen(t);
	return n ? (n + cols - 1) / cols : 1;
}

/* The log's rows at the box's columns, and the most it scrolls back by: its rows past those the box shows. */
static int log_rows(bust_console const *const c)
{
	int n = 0;
	for (int i = 0; i < c->log_count; i++) {
		n += wrapped_rows(c->log[i], c->cols);
	}
	return n;
}

static int scroll_max(bust_console const *const c)
{
	int const n = log_rows(c) - c->rows;
	return n > 0 ? n : 0;
}

void bust_console_scroll(bust_console *const c, int const rows)
{
	int const most = scroll_max(c);
	int to = c->scroll + rows;
	to = to > most ? most : to < 0 ? 0 : to;
	if (to != c->scroll) {
		c->scroll = to;
		changed(c);
	}
}

/* ---- the input line ---- */

/* The selection's ends in order; false when nothing is selected. */
static bool input_selection(bust_console const *const c, int *const a, int *const b)
{
	*a = c->cur < c->sel ? c->cur : c->sel;
	*b = c->cur < c->sel ? c->sel : c->cur;
	return *a != *b;
}

/* The line was edited: a walk through the history ends where it stands (the line is the one being typed again). */
static void input_edited(bust_console *const c)
{
	c->history_at = c->history_count;
	changed(c);
}

static void input_delete(bust_console *const c, int const a, int const b)
{
	if (a >= b) {
		return;
	}
	memmove(c->input + a, c->input + b, (size_t)(c->len - b) + 1);
	c->len -= b - a;
	c->cur = c->sel = a;
	input_edited(c);
}

static void input_set(bust_console *const c, char const *const line)
{
	snprintf(c->input, sizeof c->input, "%s", line);
	c->len = (int)strlen(c->input);
	c->cur = c->sel = c->len;
	changed(c);
}

/* Text put in at the cursor, over the selection: its printable ASCII, a tab as a space, up to its first line's end. */
void bust_console_type(bust_console *const c, char const *text)
{
	if (!text || !*text) {
		return;
	}
	int a, b;
	if (input_selection(c, &a, &b)) {
		input_delete(c, a, b);
	}
	for (; *text && *text != '\n' && *text != '\r'; text++) {
		char const ch = *text == '\t' ? ' ' : *text;
		if (ch < 0x20 || ch >= 0x7f || c->len >= BUST_CONSOLE_LINE - 1) {
			continue;
		}
		memmove(c->input + c->cur + 1, c->input + c->cur, (size_t)(c->len - c->cur) + 1);
		c->input[c->cur++] = ch;
		c->len++;
	}
	c->sel = c->cur;
	c->picked = false;
	input_edited(c);
}

/* A word is a run of letters, digits and '_'; what stands between two (spaces, symbols) goes with the word past it. */
static bool word_char(char const ch) { return isalnum((unsigned char)ch) || ch == '_'; }

static int word_before(char const *const s, int at)
{
	while (at > 0 && !word_char(s[at - 1])) {
		at--;
	}
	while (at > 0 && word_char(s[at - 1])) {
		at--;
	}
	return at;
}

static int word_after(char const *const s, int const len, int at)
{
	while (at < len && !word_char(s[at])) {
		at++;
	}
	while (at < len && word_char(s[at])) {
		at++;
	}
	return at;
}

/* The characters a to b cut out of the line into the kill buffer (Ctrl-Y puts it back). */
static void input_kill(bust_console *const c, int const a, int const b)
{
	if (a >= b) {
		return;
	}
	snprintf(c->kill, sizeof c->kill, "%.*s", b - a, c->input + a);
	input_delete(c, a, b);
}

/* Text for the system's clipboard (the caller takes it: clip_new). */
static void clip_set(bust_console *const c, char const *const text, size_t const n)
{
	size_t const k = n < sizeof c->clip - 1 ? n : sizeof c->clip - 1;
	memcpy(c->clip, text, k);
	c->clip[k] = 0;
	c->clip_new = k > 0;
}

/* The log's selection in order (a line and a column each); false when nothing of it is selected. */
static bool log_selection(bust_console const *const c, int a[2], int b[2])
{
	bool const fwd = c->pick_a[0] < c->pick_b[0] || (c->pick_a[0] == c->pick_b[0] && c->pick_a[1] <= c->pick_b[1]);
	memcpy(a, fwd ? c->pick_a : c->pick_b, 2 * sizeof a[0]);
	memcpy(b, fwd ? c->pick_b : c->pick_a, 2 * sizeof b[0]);
	return c->picked && (a[0] != b[0] || a[1] != b[1]) && b[0] < c->log_count;
}

/* Ctrl-C: the log's selected text, its lines apart, else the input's selection, else the whole input line. */
static void copy(bust_console *const c)
{
	int a[2], b[2], ia, ib;
	if (log_selection(c, a, b)) {
		static char text[sizeof c->clip];
		size_t n = 0;
		for (int i = a[0]; i <= b[0] && n < sizeof text - 1; i++) {
			int const len = (int)strlen(c->log[i]);
			int const from = i == a[0] ? (a[1] < len ? a[1] : len) : 0, to = i == b[0] ? (b[1] < len ? b[1] : len) : len;
			n += (size_t)snprintf(text + n, sizeof text - n, "%.*s%s", to > from ? to - from : 0, c->log[i] + from, i < b[0] ? "\n" : "");
		}
		clip_set(c, text, n < sizeof text ? n : sizeof text - 1);
	} else if (input_selection(c, &ia, &ib)) {
		clip_set(c, c->input + ia, (size_t)(ib - ia));
	} else {
		clip_set(c, c->input, (size_t)c->len);
	}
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

/* Up (dir -1) and Down (+1): the history's lines that begin with what was typed, older or newer, as a shell searches by
 * the line's start. The typed line is kept: Down past the newest match gives it back. A match the same as the line shown
 * is passed over. */
static void history_walk(bust_console *const c, int const dir)
{
	if (c->history_at >= c->history_count) {
		c->history_at = c->history_count;
		memcpy(c->draft, c->input, sizeof c->draft);
	}
	size_t const pl = strlen(c->draft);
	int i = c->history_at + dir;
	while (i >= 0 && i < c->history_count && (strncmp(c->history[i], c->draft, pl) || !strcmp(c->history[i], c->input))) {
		i += dir;
	}
	if (i < 0) {
		return;   /* none older: the line stays */
	}
	input_set(c, i < c->history_count ? c->history[i] : c->draft);
	c->history_at = i < c->history_count ? i : c->history_count;
}

static char const EMPTY_HINT[] = "help lists the commands (help menu, help battle); clear empties this log";

/* Enter: the line run and logged with its answer, and kept in the history. An empty line runs nothing: it says how to
 * get help, once (not again while that is the log's last line). */
static void input_enter(bust_console *const c)
{
	char line[BUST_CONSOLE_LINE];
	int a = 0, b = c->len;
	while (a < b && c->input[a] == ' ') {
		a++;
	}
	while (b > a && c->input[b - 1] == ' ') {
		b--;
	}
	snprintf(line, sizeof line, "%.*s", b - a, c->input + a);
	input_set(c, "");
	c->history_at = c->history_count;
	if (!line[0]) {
		if (!c->log_count || strcmp(c->log[c->log_count - 1], EMPTY_HINT)) {
			log_line(c, EMPTY_HINT);
		}
		c->scroll = 0;
		return;
	}
	/* a line the same as the one before it is not kept again (`a`, `b`, `a` is three lines; `a`, `a` one) */
	if (history_push(c, line) && c->history_path[0]) {
		FILE *f = fopen(c->history_path, "a");
		if (f) {
			fprintf(f, "%s\n", line); fclose(f);
		}
	}
	c->history_at = c->history_count;
	char out[1024];
	run_logged(c, line, "> ", out, sizeof out);
}

/* The cursor to `to`; with Shift the selection grows from where it began, else it ends. */
static void cursor_to(bust_console *const c, int const to, bool const shift)
{
	c->cur = to < 0 ? 0 : to > c->len ? c->len : to;
	if (!shift) {
		c->sel = c->cur;
	}
	c->picked = false;
	changed(c);
}

void bust_console_edit(bust_console *const c, int const code)
{
	int const key = code & BUST_EDIT_KEY;
	bool const ctrl = (code & BUST_EDIT_CTRL) != 0, shift = (code & BUST_EDIT_SHIFT) != 0;
	int a, b;
	bool const selected = input_selection(c, &a, &b);
	switch (key) {
	case BUST_EDIT_ENTER:
		input_enter(c);
		break;
	case BUST_EDIT_LEFT:
		cursor_to(c, ctrl ? word_before(c->input, c->cur) : selected && !shift ? a : c->cur - 1, shift);
		break;
	case BUST_EDIT_RIGHT:
		cursor_to(c, ctrl ? word_after(c->input, c->len, c->cur) : selected && !shift ? b : c->cur + 1, shift);
		break;
	case BUST_EDIT_HOME:
	case BUST_EDIT_END:
		if (ctrl) {   /* the log's oldest or newest row */
			bust_console_scroll(c, key == BUST_EDIT_HOME ? scroll_max(c) : -scroll_max(c));
		} else {
			cursor_to(c, key == BUST_EDIT_HOME ? 0 : c->len, shift);
		}
		break;
	case BUST_EDIT_BACKSPACE:
		if (selected) {
			input_delete(c, a, b);
		} else if (ctrl) {
			input_kill(c, word_before(c->input, c->cur), c->cur);
		} else {
			input_delete(c, c->cur - 1 < 0 ? 0 : c->cur - 1, c->cur);
		}
		break;
	case BUST_EDIT_DELETE:
		if (selected) {
			input_delete(c, a, b);
		} else if (ctrl) {
			input_kill(c, c->cur, word_after(c->input, c->len, c->cur));
		} else {
			input_delete(c, c->cur, c->cur + 1 > c->len ? c->len : c->cur + 1);
		}
		break;
	case BUST_EDIT_UP:
		history_walk(c, -1);
		break;
	case BUST_EDIT_DOWN:
		history_walk(c, 1);
		break;
	case BUST_EDIT_PAGE_UP:
	case BUST_EDIT_PAGE_DOWN: {
		int const page = c->rows > 1 ? c->rows - 1 : 1;
		bust_console_scroll(c, key == BUST_EDIT_PAGE_UP ? page : -page);
		break;
	}
	case BUST_EDIT_TAB:
		bust_console_complete(c);
		break;
	default:
		break;
	}
	if (!ctrl) {
		return;
	}
	switch (key) {   /* the letters held with Ctrl: a window's (C, X, V) and a shell's (A, E, U, K, W, Y, L) */
	case 'c':
		copy(c);
		break;
	case 'x':
		if (selected) {
			clip_set(c, c->input + a, (size_t)(b - a));
			input_delete(c, a, b);
		}
		break;
	case 'v':
		c->want_paste = true;
		break;
	case 'a':
		cursor_to(c, 0, false);
		break;
	case 'e':
		cursor_to(c, c->len, false);
		break;
	case 'u':
		input_kill(c, 0, c->len);
		break;
	case 'k':
		input_kill(c, c->cur, c->len);
		break;
	case 'w':
		input_kill(c, word_before(c->input, c->cur), c->cur);
		break;
	case 'y':
		bust_console_type(c, c->kill);
		break;
	case 'l':
		c->log_count = 0;
		c->scroll = 0;
		c->picked = false;
		changed(c);
		break;
	default:
		break;
	}
}

/* ---- the box ---- */

/* The text's face at a size: the font's printable ASCII drawn once into coverage (the console's text is one cell a
 * character: a fixed-pitch face), or, without a font or under 12 pixels to the em, the built-in 5 x 7 one at a whole
 * scale. */
typedef struct {
	bool made;
	bust_font const *font;
	int px;
	int cw, ch;     /* a character's cell */
	int base;       /* the baseline's row in the cell (the font), the glyph's top row (the built-in one) */
	int scale;      /* the built-in font's */
	bust_font_bitmap g[0x7f - 0x20];
} con_face;
static con_face g_face;

static void face_free(void)
{
	for (int i = 0; i < BUST_ARRAY_LEN(g_face.g); i++) {
		bust_font_bitmap_free(&g_face.g[i]);
	}
	memset(&g_face, 0, sizeof g_face);
}

static con_face const *face_for(bust_font const *font, int const px)
{
	con_face *const f = &g_face;
	if (px < 12) {
		font = NULL;
	}
	if (f->made && f->font == font && f->px == px) {
		return f;
	}
	face_free();
	f->made = true;
	f->px = px;
	if (font) {
		bust_font_metrics const m = bust_font_get_metrics(font);
		int top = 0, bottom = 0, drawn = 0;
		for (int ch = 0x21; ch < 0x7f; ch++) {
			bust_font_bitmap *const b = &f->g[ch - 0x20];
			int const glyph = bust_font_glyph(font, (u32)ch);
			bool const rendered = glyph ? bust_font_render(font, glyph, (f32)px, 0.0f, b) : false;
			if (!rendered) {
				memset(b, 0, sizeof *b);
				continue;
			}
			top = b->top < top ? b->top : top;
			bottom = b->top + b->h > bottom ? b->top + b->h : bottom;
			drawn++;
		}
		int const lead = px / 8;
		f->cw = m.units_per_em > 0 ? (bust_font_advance(font, bust_font_glyph(font, '0')) * px + m.units_per_em / 2) / m.units_per_em : 0;
		f->ch = bottom - top + 2 * lead;
		f->base = lead - top;
		if (drawn && f->cw > 0) {
			f->font = font;
			return f;
		}
		face_free();
		f->made = true;
		f->px = px;
	}
	f->scale = px / 8 > 0 ? px / 8 : 1;
	f->cw = 6 * f->scale;
	f->ch = 9 * f->scale;
	f->base = f->scale;
	return f;
}

/* The colours, 0x00RRGGBB. */
enum {
	COL_EDGE = 0x00596270, COL_PANEL = 0x002b2e35, COL_TITLE = 0x003c4250, COL_TITLE_TEXT = 0x00e8e8e8, COL_PANE = 0x0016181c,
	COL_FIELD = 0x000f1114, COL_TEXT = 0x00d8d8d8, COL_TYPED = 0x00ffe070, COL_NET = 0x0060c0ff, COL_ERROR = 0x00ff7868,
	COL_WARNING = 0x00ffb050, COL_INPUT = 0x0090ff90, COL_PICK = 0x002f4f8c, COL_TRACK = 0x0022252b, COL_THUMB = 0x00596270,
	COL_HELD = 0x008a96a8,
};

typedef struct { u32 *px; int w, h; } canvas;

static void fill(canvas const *const cv, int x, int y, int w, int h, u32 const colour)
{
	if (x < 0) {
		w += x; x = 0;
	}
	if (y < 0) {
		h += y; y = 0;
	}
	w = x + w > cv->w ? cv->w - x : w;
	h = y + h > cv->h ? cv->h - y : h;
	for (int j = 0; j < h; j++) {
		u32 *const row = cv->px + (size_t)(y + j) * (size_t)cv->w + x;
		for (int i = 0; i < w; i++) {
			row[i] = colour;
		}
	}
}

/* `fg` over `bg` by a coverage of 0..255. */
static u32 blend(u32 const bg, u32 const fg, int const cov)
{
	u32 out = 0;
	for (int s = 0; s < 24; s += 8) {
		int const b = (int)(bg >> s & 0xff), f = (int)(fg >> s & 0xff);
		out |= (u32)(b + (f - b) * cov / 255) << s;
	}
	return out;
}

/* A character in the cell whose top-left corner is (x, y). */
static void put_char(canvas const *const cv, con_face const *const f, int const x, int const y, char const ch, u32 const colour)
{
	if (ch <= 0x20 || ch >= 0x7f) {
		return;
	}
	if (!f->font) {
		u8 const *const g = bust_hud_glyph5x7(ch);
		for (int col = 0; col < 5; col++) {
			for (int row = 0; row < 7; row++) {
				if (g[col] & (1 << row)) {
					fill(cv, x + col * f->scale, y + f->base + row * f->scale, f->scale, f->scale, colour);
				}
			}
		}
		return;
	}
	bust_font_bitmap const *const b = &f->g[ch - 0x20];
	for (int j = 0; j < b->h; j++) {
		int const yy = y + f->base + b->top + j;
		if (yy < 0 || yy >= cv->h) {
			continue;
		}
		for (int i = 0; i < b->w; i++) {
			int const xx = x + b->left + i, cov = b->pixels[(size_t)j * (size_t)b->w + (size_t)i];
			if (cov && xx >= 0 && xx < cv->w) {
				u32 *const p = cv->px + (size_t)yy * (size_t)cv->w + xx;
				*p = blend(*p, colour, cov);
			}
		}
	}
}

static void put_text(canvas const *const cv, con_face const *const f, int x, int const y, char const *t, int const n, u32 const colour)
{
	for (int i = 0; i < n && t[i]; i++, x += f->cw) {
		put_char(cv, f, x, y, t[i], colour);
	}
}

/* The text's size on a w x h space: 8 pixels to the em a 480 lines of its shorter side, so an upright phone's text is as
 * large as held across, and no smaller than 16 of the display's points where its density is known. */
static int text_px(bust_console const *const c, int const w, int const h)
{
	int const side = w < h ? w : h, steps = (side + 240) / 480;
	int px = 8 * (steps > 1 ? steps : 1);
	int const dense = 8 * (int)(2.0f * c->density + 0.5f);
	return dense > px ? dense : px;
}

bust_console_geom bust_console_layout(bust_console *const c, int const w, int const h)
{
	bust_console_geom g;
	memset(&g, 0, sizeof g);
	g.text_px = text_px(c, w, h);
	con_face const *const f = face_for(c->font, g.text_px);
	int const u = g.text_px / 8;
	g.unit = u;
	g.cw = f->cw;
	g.ch = f->ch;
	g.pad = 3 * u;
	g.title_h = g.ch + 2 * u;
	g.bar_w = 5 * u;
	g.grip = 2 * (u + g.pad);
	int const frame = 2 * (u + g.pad), chrome_w = frame + 2 * g.pad + g.bar_w, chrome_h = frame + g.title_h + 2 * u + g.pad + g.ch + 2 * u;
	/* a space of another size (the window resized, the picture instead of the window): the box at its first place there,
	 * as wide as 62 % of the space or 90 columns, 60 % of its height, across its middle near the top (above a touch
	 * keyboard: the top 44 %) */
	if (c->box_for[0] != w || c->box_for[1] != h || c->box_px != g.text_px) {
		c->box_for[0] = w; c->box_for[1] = h; c->box_px = g.text_px;
		int const wide = 90 * g.cw + chrome_w;
		c->box[2] = w * 62 / 100 > wide ? w * 62 / 100 : wide;
		c->box[1] = c->keyboard_below ? h * 2 / 100 : h * 6 / 100;
		c->box[1] = c->box[1] < c->keep_top ? c->keep_top : c->box[1];
		c->box[3] = c->keyboard_below ? h * 44 / 100 - c->box[1] : h * 60 / 100;
		c->box[0] = (w - c->box[2]) / 2;
	}
	/* never smaller than 20 columns by 2 rows, never past the space */
	int const least_w = 20 * g.cw + chrome_w, least_h = 2 * g.ch + chrome_h;
	c->box[2] = c->box[2] < least_w ? least_w : c->box[2];
	c->box[3] = c->box[3] < least_h ? least_h : c->box[3];
	c->box[2] = c->box[2] > w ? w : c->box[2];
	c->box[3] = c->box[3] > h ? h : c->box[3];
	c->box[0] = c->box[0] > w - c->box[2] ? w - c->box[2] : c->box[0];
	c->box[1] = c->box[1] > h - c->box[3] ? h - c->box[3] : c->box[1];
	c->box[0] = c->box[0] < 0 ? 0 : c->box[0];
	c->box[1] = c->box[1] < c->keep_top && c->keep_top + c->box[3] <= h ? c->keep_top : c->box[1] < 0 ? 0 : c->box[1];
	g.x = c->box[0]; g.y = c->box[1]; g.w = c->box[2]; g.h = c->box[3];
	/* inside the box, from its own corner: the title bar with the close button at its right end, the log's pane with
	 * its scroll bar, the input field at the foot */
	g.close_x = g.w - u - g.title_h;
	g.in_h = g.ch + 2 * u;
	g.in_x = u + g.pad;
	g.in_w = g.w - 2 * (u + g.pad);
	g.in_y = g.h - u - g.pad - g.in_h;
	g.in_cols = (g.in_w - 2 * g.pad) / g.cw - 2;
	g.in_cols = g.in_cols < 1 ? 1 : g.in_cols;
	g.pane_x = u + g.pad;
	g.pane_y = u + g.title_h + g.pad;
	g.pane_w = g.w - 2 * (u + g.pad);
	g.pane_h = g.in_y - g.pad - g.pane_y;
	g.bar_x = g.pane_x + g.pane_w - g.bar_w;
	g.log_x = g.pane_x + g.pad;
	g.log_y = g.pane_y + u;
	g.cols = (g.pane_w - g.bar_w - 2 * g.pad) / g.cw;
	g.rows = (g.pane_h - 2 * u) / g.ch;
	g.cols = g.cols < 1 ? 1 : g.cols;
	g.rows = g.rows < 1 ? 1 : g.rows > BUST_CONSOLE_ROWS ? BUST_CONSOLE_ROWS : g.rows;
	if (c->cols != g.cols || c->rows != g.rows) {
		c->cols = g.cols; c->rows = g.rows;
		changed(c);
	}
	/* the log's rows and the scroll within them; the bar's thumb is the shown rows' share of the track */
	int const total = log_rows(c), most = total > g.rows ? total - g.rows : 0;
	c->scroll = c->scroll > most ? most : c->scroll < 0 ? 0 : c->scroll;
	g.total = total;
	g.top = most - c->scroll;
	g.thumb_h = total > g.rows ? g.pane_h * g.rows / total : g.pane_h;
	g.thumb_h = g.thumb_h < 4 * u ? 4 * u : g.thumb_h;
	g.thumb_y = g.pane_y + (most ? (g.pane_h - g.thumb_h) * g.top / most : 0);
	/* a line longer than the field shows the part the cursor is in */
	if (c->cur < c->in_first) {
		c->in_first = c->cur;
	}
	if (c->cur > c->in_first + g.in_cols - 1) {
		c->in_first = c->cur - (g.in_cols - 1);
	}
	if (c->in_first > 0 && c->len - c->in_first < g.in_cols - 1) {
		c->in_first = c->len - (g.in_cols - 1) > 0 ? c->len - (g.in_cols - 1) : 0;
	}
	g.in_text_x = g.in_x + g.pad + 2 * g.cw;
	return g;
}

/* The log line and the character in it that the log's row `row` (counted from its oldest) begins with; false past the
 * last row. */
static bool row_at(bust_console const *const c, int row, int *const line, int *const from)
{
	for (int i = 0; i < c->log_count; i++) {
		int const n = wrapped_rows(c->log[i], c->cols);
		if (row < n) {
			*line = i; *from = row * c->cols;
			return true;
		}
		row -= n;
	}
	return false;
}

/* The box's pixels (g.w x g.h, opaque): what both ways of showing it draw. */
static void paint(bust_console const *const c, bust_console_geom const *const g, canvas const *const cv)
{
	con_face const *const f = face_for(c->font, g->text_px);
	int const u = g->unit;
	fill(cv, 0, 0, g->w, g->h, COL_EDGE);
	fill(cv, u, u, g->w - 2 * u, g->h - 2 * u, COL_PANEL);
	fill(cv, u, u, g->w - 2 * u, g->title_h, COL_TITLE);
	put_text(cv, f, u + g->pad, 2 * u, "CONSOLE", 7, COL_TITLE_TEXT);
	put_char(cv, f, g->close_x + (g->title_h - g->cw) / 2, 2 * u, 'x', COL_TITLE_TEXT);
	/* the log: its rows from the top, wrapped at the columns, the selected characters on the selection's colour */
	fill(cv, g->pane_x, g->pane_y, g->pane_w, g->pane_h, COL_PANE);
	int a[2], b[2];
	bool const picked = log_selection(c, a, b);
	for (int r = 0; r < g->rows; r++) {
		int line, from;
		if (!row_at(c, g->top + r, &line, &from)) {
			break;
		}
		char const *const t = c->log[line];
		int const len = (int)strlen(t), n = len - from < g->cols ? len - from : g->cols, y = g->log_y + r * g->ch;
		u32 const colour = !strncmp(t, "> ", 2) ? COL_TYPED : !strncmp(t, "net> ", 5) ? COL_NET : !strncmp(t, "error", 5) ? COL_ERROR
			: !strncmp(t, "warning", 7) ? COL_WARNING : COL_TEXT;
		if (picked && line >= a[0] && line <= b[0]) {
			int const s0 = line == a[0] ? a[1] : 0, s1 = line == b[0] ? b[1] : len + 1;   /* a whole line takes its end too */
			int const k0 = s0 > from ? s0 - from : 0, k1 = s1 - from < g->cols ? s1 - from : g->cols;
			if (k1 > k0) {
				fill(cv, g->log_x + k0 * g->cw, y, (k1 - k0) * g->cw, g->ch, COL_PICK);
			}
		}
		put_text(cv, f, g->log_x, y, t + from, n, colour);
	}
	fill(cv, g->bar_x, g->pane_y, g->bar_w, g->pane_h, COL_TRACK);
	fill(cv, g->bar_x + u, g->thumb_y, g->bar_w - 2 * u, g->thumb_h, c->drag == BUST_CONSOLE_DRAG_BAR ? COL_HELD : COL_THUMB);
	/* the input field: the prompt, the line from the first character shown, its selection, the cursor's bar */
	fill(cv, g->in_x, g->in_y, g->in_w, g->in_h, COL_FIELD);
	int const ty = g->in_y + u;
	put_char(cv, f, g->in_x + g->pad, ty, '>', COL_INPUT);
	int sa, sb;
	if (input_selection(c, &sa, &sb)) {
		int const k0 = sa > c->in_first ? sa - c->in_first : 0, k1 = sb - c->in_first < g->in_cols ? sb - c->in_first : g->in_cols;
		if (k1 > k0) {
			fill(cv, g->in_text_x + k0 * g->cw, ty, (k1 - k0) * g->cw, g->ch, COL_PICK);
		}
	}
	put_text(cv, f, g->in_text_x, ty, c->input + c->in_first, g->in_cols, COL_INPUT);
	fill(cv, g->in_text_x + (c->cur - c->in_first) * g->cw, ty, u, g->ch, COL_TITLE_TEXT);
	/* the resize grip: three strokes across the box's bottom right corner */
	for (int k = 1; k <= 3; k++) {
		for (int i = 0; i < k * 2 * u; i++) {
			fill(cv, g->w - 2 * u - i, g->h - 2 * u - (k * 2 * u - 1 - i), 1, 1, COL_HELD);
		}
	}
}

/* The box painted, kept until what it shows changes: one picture for the window's layer and for a composed still. */
static struct { u32 *px; int w, h, text_px; u32 serial; bust_font const *font; bool valid; } g_box;

static u32 const *box_pixels(bust_console const *const c, bust_console_geom const *const g, bool *const fresh)
{
	*fresh = false;
	if (g_box.valid && g_box.w == g->w && g_box.h == g->h && g_box.text_px == g->text_px && g_box.serial == c->serial - c->moves
		&& g_box.font == c->font) {
		return g_box.px;
	}
	if (!g_box.px || g_box.w != g->w || g_box.h != g->h) {
		bust_free(g_box.px);
		g_box.px = bust_alloc((size_t)g->w * (size_t)g->h * sizeof *g_box.px);
		g_box.valid = false;
		if (!g_box.px) {
			return NULL;
		}
	}
	g_box.w = g->w; g_box.h = g->h; g_box.text_px = g->text_px; g_box.serial = c->serial - c->moves; g_box.font = c->font;
	g_box.valid = true;
	paint(c, g, &(canvas){ g_box.px, g->w, g->h });
	*fresh = true;
	return g_box.px;
}

void bust_console_compose(bust_console *const c, u32 *const px, int const w, int const h)
{
	if (!px || w < 1 || h < 1) {
		return;
	}
	bust_console_geom const g = bust_console_layout(c, w, h);
	bool fresh;
	u32 const *const box = box_pixels(c, &g, &fresh);
	if (!box) {
		return;
	}
	for (int y = 0; y < g.h; y++) {
		memcpy(px + (size_t)(g.y + y) * (size_t)w + g.x, box + (size_t)y * (size_t)g.w, (size_t)g.w * sizeof *px);
	}
}

/* The window's layer holds the box as textures of at most this many pixels a side. */
enum { BOX_TILE = 512, BOX_TILES = 64 };
static struct { u32 tex[BOX_TILES]; int count, w, h; bust_renderer const *r; } g_tiles;

static void tiles_free(bust_renderer *const r)
{
	for (int i = 0; i < g_tiles.count; i++) {
		if (g_tiles.tex[i] && g_tiles.r == r) {
			bust_gfx_free_texture(r, g_tiles.tex[i]);
		}
	}
	memset(&g_tiles, 0, sizeof g_tiles);
}

void bust_console_release(bust_renderer *const r)
{
	if (g_tiles.count && r) {
		tiles_free(r);
	}
	if (g_box.px) {
		bust_free(g_box.px);
		memset(&g_box, 0, sizeof g_box);
	}
	if (g_face.made) {
		face_free();
	}
}

bool bust_console_draw(bust_console *const c, bust_renderer *const r, int const w, int const h)
{
	if (!c || !r || w < 1 || h < 1 || !bust_gfx_screen_begin(r, w, h)) {
		return false;
	}
	bust_console_geom const g = bust_console_layout(c, w, h);
	bool fresh;
	u32 const *const box = box_pixels(c, &g, &fresh);
	int const across = (g.w + BOX_TILE - 1) / BOX_TILE, down = (g.h + BOX_TILE - 1) / BOX_TILE;
	if (g_tiles.r != r) {
		memset(&g_tiles, 0, sizeof g_tiles);   /* a renderer made again holds none of the old ids */
	}
	if (box && across * down <= BOX_TILES && (fresh || !g_tiles.count || g_tiles.w != g.w || g_tiles.h != g.h)) {
		tiles_free(r);
		g_tiles.r = r; g_tiles.w = g.w; g_tiles.h = g.h; g_tiles.count = across * down;
		for (int k = 0; k < g_tiles.count; k++) {
			int const x0 = k % across * BOX_TILE, y0 = k / across * BOX_TILE;
			int const tw = g.w - x0 < BOX_TILE ? g.w - x0 : BOX_TILE, th = g.h - y0 < BOX_TILE ? g.h - y0 : BOX_TILE;
			u8 *const rgba = bust_alloc((size_t)tw * (size_t)th * 4);
			if (!rgba) {
				continue;
			}
			for (int y = 0; y < th; y++) {
				u32 const *const src = box + (size_t)(y0 + y) * (size_t)g.w + x0;
				u8 *const dst = rgba + (size_t)y * (size_t)tw * 4;
				for (int x = 0; x < tw; x++) {
					dst[4 * x] = (u8)(src[x] >> 16); dst[4 * x + 1] = (u8)(src[x] >> 8); dst[4 * x + 2] = (u8)src[x];
					dst[4 * x + 3] = 255;   /* opaque (no STP) */
				}
			}
			bust_texture t;
			memset(&t, 0, sizeof t);
			t.w = (u32)tw; t.h = (u32)th; t.direct = true; t.rgba = rgba;
			g_tiles.tex[k] = bust_gfx_upload_texture(r, &t);   /* the renderer takes the plane */
			if (!g_tiles.tex[k]) {
				bust_free(rgba);
			}
		}
	}
	for (int k = 0; k < g_tiles.count; k++) {
		if (!g_tiles.tex[k]) {
			continue;
		}
		int const x0 = k % across * BOX_TILE, y0 = k / across * BOX_TILE;
		int const tw = g.w - x0 < BOX_TILE ? g.w - x0 : BOX_TILE, th = g.h - y0 < BOX_TILE ? g.h - y0 : BOX_TILE;
		bust_poly p;
		bust_poly_quad(&p, (f32)(g.x + x0), (f32)(g.y + y0), (f32)(g.x + x0 + tw), (f32)(g.y + y0 + th));
		bust_poly_window(&p, g_tiles.tex[k], 0, 0, 0, (f32)tw, (f32)th);
		bust_gfx_submit(r, &p);
	}
	bust_gfx_screen_end(r);
	return true;
}

/* ---- the mouse ---- */

/* The log's line and column under the box's point (x, y), the nearest when outside the text. */
static void log_at(bust_console const *const c, bust_console_geom const *const g, int const x, int const y, int at[2])
{
	int row = (y - g->log_y) / g->ch, col = (x - g->log_x + g->cw / 2) / g->cw;
	row = y < g->log_y ? 0 : row >= g->rows ? g->rows - 1 : row;
	col = col < 0 ? 0 : col > g->cols ? g->cols : col;
	int line, from;
	if (!row_at(c, g->top + row, &line, &from)) {
		at[0] = c->log_count ? c->log_count - 1 : 0;
		at[1] = c->log_count ? (int)strlen(c->log[c->log_count - 1]) : 0;
		return;
	}
	int const len = (int)strlen(c->log[line]);
	at[0] = line;
	at[1] = from + col > len ? len : from + col;
}

static int input_at(bust_console const *const c, bust_console_geom const *const g, int const x)
{
	int const col = c->in_first + (x - g->in_text_x + g->cw / 2) / g->cw;
	return x < g->in_text_x ? c->in_first : col > c->len ? c->len : col;
}

bool bust_console_mouse(bust_console *const c, int const w, int const h, int const x, int const y, bool const pressed, bool const held,
	bool const released, int const wheel)
{
	bust_console_geom const g = bust_console_layout(c, w, h);
	int const lx = x - g.x, ly = y - g.y, u = g.unit;
	bool const inside = lx >= 0 && ly >= 0 && lx < g.w && ly < g.h;
	if (wheel && inside) {
		bust_console_scroll(c, wheel * 3);
	}
	if (pressed) {
		c->drag = BUST_CONSOLE_DRAG_NONE;
		if (!inside) {
			return false;
		}
		changed(c);
		if (ly < u + g.title_h) {
			if (lx >= g.close_x) {
				c->want_close = true;
			} else {
				c->drag = BUST_CONSOLE_DRAG_MOVE; c->grab[0] = lx; c->grab[1] = ly;
			}
		} else if (lx >= g.w - g.grip && ly >= g.h - g.grip) {
			c->drag = BUST_CONSOLE_DRAG_SIZE; c->grab[0] = g.w - lx; c->grab[1] = g.h - ly;
		} else if (ly >= g.in_y - g.pad / 2) {
			c->drag = BUST_CONSOLE_DRAG_INPUT;
			c->cur = c->sel = input_at(c, &g, lx);
			c->picked = false;
		} else if (lx >= g.bar_x && lx < g.bar_x + g.bar_w + g.pad) {
			if (ly >= g.thumb_y && ly < g.thumb_y + g.thumb_h) {
				c->drag = BUST_CONSOLE_DRAG_BAR; c->grab[1] = ly - g.thumb_y;
			} else {   /* the track: a page toward the click */
				bust_console_scroll(c, ly < g.thumb_y ? g.rows - 1 : 1 - g.rows);
			}
		} else if (ly >= g.pane_y && ly < g.pane_y + g.pane_h) {
			c->drag = BUST_CONSOLE_DRAG_LOG;
			log_at(c, &g, lx, ly, c->pick_a);
			memcpy(c->pick_b, c->pick_a, sizeof c->pick_b);
			c->picked = true;
			c->sel = c->cur;
		}
	} else if (held) {
		switch (c->drag) {
		case BUST_CONSOLE_DRAG_MOVE:
			if (x - c->grab[0] != c->box[0] || y - c->grab[1] != c->box[1]) {
				c->box[0] = x - c->grab[0]; c->box[1] = y - c->grab[1];
				c->serial++; c->moves++;   /* shown elsewhere, not painted again */
			}
			break;
		case BUST_CONSOLE_DRAG_SIZE:
			if (lx + c->grab[0] != c->box[2] || ly + c->grab[1] != c->box[3]) {
				c->box[2] = lx + c->grab[0]; c->box[3] = ly + c->grab[1];
				changed(c);
			}
			break;
		case BUST_CONSOLE_DRAG_BAR: {
			int const most = g.total > g.rows ? g.total - g.rows : 0, range = g.pane_h - g.thumb_h;
			int t = ly - c->grab[1] - g.pane_y;
			t = t < 0 ? 0 : t > range ? range : t;
			bust_console_scroll(c, (range ? most - (t * most + range / 2) / range : 0) - c->scroll);
			break;
		}
		case BUST_CONSOLE_DRAG_INPUT: {
			int const to = input_at(c, &g, lx);
			if (to != c->cur) {
				c->cur = to;
				changed(c);
			}
			break;
		}
		case BUST_CONSOLE_DRAG_LOG: {
			int at[2];
			if (ly < g.pane_y) {   /* past the pane: the log follows the pointer */
				bust_console_scroll(c, 1);
			} else if (ly >= g.pane_y + g.pane_h) {
				bust_console_scroll(c, -1);
			}
			bust_console_geom const now = bust_console_layout(c, w, h);
			log_at(c, &now, lx, ly, at);
			if (at[0] != c->pick_b[0] || at[1] != c->pick_b[1]) {
				memcpy(c->pick_b, at, sizeof c->pick_b);
				changed(c);
			}
			break;
		}
		default:
			break;
		}
	}
	if (released || !held) {
		if (c->drag == BUST_CONSOLE_DRAG_LOG && c->pick_a[0] == c->pick_b[0] && c->pick_a[1] == c->pick_b[1]) {
			c->picked = false;   /* a click selects nothing */
		}
		if (c->drag != BUST_CONSOLE_DRAG_NONE) {
			c->drag = BUST_CONSOLE_DRAG_NONE;
			changed(c);
			return true;
		}
	}
	return inside || c->drag != BUST_CONSOLE_DRAG_NONE;
}

/* Completion (Tab): the candidates for word `k` of the line, after the words before it. */
enum { COMPLETE_MAX = 96 };
static int complete_candidates(bust_console const *c, char **w, int k, char (*out)[48])
{
	int n = 0;
#define ADD(s) do { if (n < COMPLETE_MAX) snprintf(out[n++], 48, "%s", (s)); } while (0)
	static char const *const commands[] = { "help", "battle", "end", "audio", "system", "ab", "cheat", "state", "dancers", "hud",
		"light", "shadows", "fog", "auto", "freecam", "tier", "level", "reset", "restart", "pause", "resume", "step", "speed", "lua", "mod", "errors", "clear", "sky", "hold", "live", "stage", "prof", "fx", "shaders", "upscale" };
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
			{ "errors", "on off" }, { "sky", "early late auto 0 1 2 3 4 5 6 only all gradient order halves interleave reset help" }, { "hold", "on off" }, { "stage", "on off" }, { "live", "on off" }, { "prof", "on off reset" }, { "speed", "1 2 4 8 16 max" }, { "shaders", "reload" },
			{ "upscale", "method dancers detail text" } };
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
	if (k == 2 && !strcmp(cmd, "upscale")) {
		if (!strcmp(w[1], "method")) {
			ADD("adaptive"); ADD("edge"); ADD("scale"); ADD("mmpx"); ADD("smooth"); ADD("contour"); ADD("next"); ADD("prev");
		} else if (!strcmp(w[1], "dancers")) {
			ADD("off"); ADD("2"); ADD("3"); ADD("4");
		} else if (!strcmp(w[1], "detail")) {
			ADD("whole"); ADD("soft");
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

/* The choices in order: numbers by their value, before the words, the words by their letters. */
static int candidate_cmp(void const *const pa, void const *const pb)
{
	char const *const a = pa, *const b = pb;
	char *ea, *eb;
	long const na = strtol(a, &ea, 10), nb = strtol(b, &eb, 10);
	bool const a_num = ea != a && !*ea, b_num = eb != b && !*eb;
	if (a_num != b_num) {
		return a_num ? -1 : 1;
	}
	if (a_num && na != nb) {
		return na < nb ? -1 : 1;
	}
	return strcmp(a, b);
}

void bust_console_complete(bust_console *c)
{
	changed(c);
	bool const again = c->tab_serial == c->serial - 1 && c->tab_listed == false && c->tab_ambiguous;
	/* the words before the cursor; the last one is being typed (empty after a space). What follows the cursor stays */
	char line[BUST_CONSOLE_LINE], tail[BUST_CONSOLE_LINE];
	snprintf(line, sizeof line, "%.*s", c->cur, c->input);
	snprintf(tail, sizeof tail, "%s", c->input + c->cur);
	char *w[12] = { 0 };
	int k = 0;
	bool const fresh = c->cur == 0 || c->input[c->cur - 1] == ' ';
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
	/* the choices that begin with the word, in order */
	int m = 0;
	for (int i = 0; i < nc; i++) {
		if (!strncmp(cand[i], part, pl)) {
			if (m != i) {
				memcpy(cand[m], cand[i], sizeof cand[0]);
			}
			m++;
		}
	}
	qsort(cand, (size_t)m, sizeof cand[0], candidate_cmp);
	size_t common = m ? strlen(cand[0]) : 0;
	for (int i = 1; i < m; i++) {
		size_t j = 0;
		while (j < common && cand[i][j] == cand[0][j]) {
			j++;
		}
		common = j;
	}
	c->tab_ambiguous = m > 1;
	c->tab_listed = false;
	if (m == 0) {
		c->tab_serial = c->serial; return;
	}
	/* the word grown to what the choices share (the whole of the only one, and a space after it) */
	if (common > pl || m == 1) {
		int const keep = c->cur - (int)pl;
		bool const space = m == 1 && tail[0] != ' ';
		char grown[64];
		snprintf(grown, sizeof grown, "%.*s%s", (int)common, cand[0], space ? " " : "");
		c->input[keep] = 0;
		c->len = c->cur = c->sel = keep;
		bust_console_type(c, grown);
		int const cur = c->cur;
		bust_console_type(c, tail);
		c->cur = c->sel = cur;
		c->tab_serial = c->serial;
		return;
	}
	if (again) {   /* a second Tab with nothing grown: the choices into the log, as a shell lists them */
		char row[BUST_CONSOLE_LINE];
		size_t o = 0;
		row[0] = 0;
		for (int i = 0; i < m; i++) {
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
