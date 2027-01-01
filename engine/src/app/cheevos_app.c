/* cheevos_app.c — see cheevos_app.h. */
#include "cheevos_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "../cheevos/cheevos_http.h"
#include "../game/exe.h"
#include "../game/region.h"
#include "cheevos_badge.h"
#include "translate.h"

#if defined(__ANDROID__)
#define CHEEVOS_OS "Android"
#elif defined(_WIN32)
#define CHEEVOS_OS "Windows"
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#define CHEEVOS_OS "iOS"
#else
#define CHEEVOS_OS "macOS"
#endif
#elif defined(__linux__)
#define CHEEVOS_OS "Linux"
#else
#define CHEEVOS_OS "Unknown"
#endif

enum { CHEEVOS_FRAMES_MAX = 8 };   /* the frames one pass makes up after a hitch; the rest are dropped */

struct bust_cheevos_app {
	bust_cheevos *ra;
	bust_cheevos_http *http;
	bust_cheevos_badges *badges;
	char path[1200];        /* cheevos.txt */
	bool by_password;       /* this run's login came from --ra-login: its token is written */
	bool asked;             /* the set was asked for, the memory map declared */
	bool ticked;            /* a round's tick judged a frame since the last pass */
	bool failed, out, no_set;   /* the login failed; the player logged out; the disc has no set */
	u64 last_micros;
	u64 frame_debt;         /* console frames due, in micro-frames (frames x 1e6) */
	bust_cheevos_event notices[8];
	u8 notice_info[8];      /* a notice asked for from the list (bust_cheevos_app_show): 1 earned, 2 not yet; 0 an event */
	int notice_first, notice_count;
};

static void kept_read(char const *const path, char user[64], char token[64])
{
	user[0] = token[0] = 0;
	FILE *const f = fopen(path, "r");
	if (!f) {
		return;
	}
	char line[200];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!strncmp(line, "user ", 5)) {
			snprintf(user, 64, "%.63s", line + 5);
		} else if (!strncmp(line, "token ", 6)) {
			snprintf(token, 64, "%.63s", line + 6);
		}
	}
	fclose(f);
}

static void kept_write(char const *const path, char const *const user, char const *const token)
{
	FILE *const f = fopen(path, "w");
	if (!f) {
		bust_errorf("ra: cannot write %s\n", path);
		return;
	}
#ifndef _WIN32
	chmod(path, 0600);   /* the token logs in as the user */
#endif
	fprintf(f, "user %s\ntoken %s\n", user, token);
	fclose(f);
}

bust_cheevos_app *bust_cheevos_app_start(char const *const settings_path, char const *const version, char const *const login_user,
	char const *const password)
{
#if !defined(BUST_CHEEVOS)
	(void)settings_path; (void)version; (void)password; (void)kept_read;
	if (login_user && *login_user) {
		bust_errorf("ra: this build has no RetroAchievements\n");
	}
	return NULL;
#else
	char path[1200], user[64], token[64];
	char const *const slash = settings_path ? strrchr(settings_path, '/') : NULL;
	snprintf(path, sizeof(path), "%.*scheevos.txt", slash ? (int)(slash - settings_path + 1) : 0, settings_path ? settings_path : "");
	kept_read(path, user, token);
	bool const by_password = login_user && *login_user;
	if (by_password && !(password && *password)) {
		bust_errorf("ra: a login by name needs its password (--ra-login: in BUST_RA_PASSWORD)\n");
		return NULL;
	}
	if (!by_password && !(user[0] && token[0])) {
		return NULL;
	}
	bust_cheevos_app *const c = calloc(1, sizeof(*c));
	if (!c) {
		return NULL;
	}
	c->http = bust_cheevos_http_open();
	if (!c->http) {
		bust_log("ra: no HTTPS client on this system: RetroAchievements is off");
		free(c);
		return NULL;
	}
	c->ra = bust_cheevos_open(version, CHEEVOS_OS, bust_cheevos_http_send, c->http);
	if (!c->ra) {
		bust_cheevos_http_close(c->http);
		free(c);
		return NULL;
	}
	char const *const host = getenv("BUST_RA_HOST");   /* a test's server */
	if (host && *host) {
		bust_cheevos_set_host(c->ra, host);
	}
	snprintf(c->path, sizeof(c->path), "%s", path);
	c->badges = bust_cheevos_badges_open(c->http, bust_cheevos_user_agent(c->ra), host);
	c->by_password = by_password;
	bust_log("ra: logging in as %s (%s)", by_password ? login_user : user, bust_cheevos_user_agent(c->ra));
	if (by_password) {
		bust_cheevos_login_password(c->ra, login_user, password);
	} else {
		bust_cheevos_login_token(c->ra, user, token);
	}
	return c;
#endif
}

void bust_cheevos_app_login(bust_cheevos_app *const c, char const *const user, char const *const password)
{
	if (!c || bust_cheevos_logged_in(c->ra) || !user || !*user || !password || !*password) {
		return;
	}
	c->by_password = true;
	c->out = c->failed = c->no_set = c->asked = false;
	bust_log("ra: logging in as %s (%s)", user, bust_cheevos_user_agent(c->ra));
	bust_cheevos_login_password(c->ra, user, password);
}

void bust_cheevos_app_stop(bust_cheevos_app *const c)
{
	if (!c) {
		return;
	}
	/* the workers end before the client their answers would reach */
	bust_cheevos_http_close(c->http);
	bust_cheevos_badges_close(c->badges);
	bust_cheevos_close(c->ra);
	free(c);
}

bust_cheevos *bust_cheevos_app_client(bust_cheevos_app *const c)
{
	return c ? c->ra : NULL;
}

static void notice_push(bust_cheevos_app *const c, bust_cheevos_event const *const e)
{
	if (c->notice_count == 8) {
		c->notice_first = (c->notice_first + 1) % 8;
		c->notice_count--;
	}
	int const at = (c->notice_first + c->notice_count++) % 8;
	c->notices[at] = *e;
	c->notice_info[at] = 0;
}

/* The set of the running disc, once: by the hash of its boot file. */
static void ask_set(bust_cheevos_app *const c, bust_assets *const assets)
{
	size_t size = 0;
	u8 const *const exe = assets ? bust_exe_file(assets, &size) : NULL;
	if (!exe) {
		return;   /* no disc yet: the next pass looks again */
	}
	c->asked = true;
	char hash[33];
	char const *const name = bust_region_exe_name(bust_region_get());
	if (!bust_cheevos_hash(name, exe, size, hash)) {
		bust_errorf("ra: %s is not an executable to hash\n", name);
		return;
	}
	bust_log("ra: asking for the set of %s", name);
	bust_cheevos_map_declare(c->ra);   /* the edition is the disc's by now */
	bust_cheevos_load(c->ra, hash);
}

/* The loaded set in the log: how many achievements, how many earned, how many the engine cannot judge yet; their pictures
 * asked for. */
static void set_loaded(bust_cheevos_app *const c)
{
	static bust_cheevos_achievement list[256];
	int const n = bust_cheevos_achievements(c->ra, list, 256);
	int unlocked = 0, unsupported = 0;
	for (int i = 0; i < n && i < 256; i++) {
		unlocked += list[i].unlocked;
		unsupported += list[i].unsupported;
		char name[32], url[256];
		if (bust_cheevos_badge(c->ra, list[i].id, name, sizeof name, url, sizeof url)) {
			bust_cheevos_badges_want(c->badges, name, url);
		}
	}
	bust_log("ra: %d achievements, %d earned, %d on memory the engine does not serve", n, unlocked, unsupported);
}

void bust_cheevos_app_pass(bust_cheevos_app *const c, bust_assets *const assets, u64 const now_micros, int const hz)
{
	if (!c) {
		return;
	}
	bust_cheevos_http_pump(c->http, c->ra);
	bust_cheevos_badges_pass(c->badges);
	if (!c->asked && bust_cheevos_logged_in(c->ra)) {
		ask_set(c, assets);
	}
	if (c->ticked) {
		/* the round's ticks are the console's frames: none by the clock, and no debt kept from them */
		c->ticked = false;
		c->frame_debt = 0;
	} else if (bust_cheevos_loaded(c->ra)) {
		u64 const passed = c->last_micros ? now_micros - c->last_micros : 0;
		c->frame_debt += passed * (u64)hz;
		int frames = (int)(c->frame_debt / 1000000u);
		c->frame_debt %= 1000000u;
		if (frames > CHEEVOS_FRAMES_MAX) {
			frames = CHEEVOS_FRAMES_MAX;
		}
		for (int i = 0; i < frames; i++) {
			bust_cheevos_frame(c->ra);
		}
	} else {
		bust_cheevos_idle(c->ra);
	}
	c->last_micros = now_micros;

	bust_cheevos_event e;
	while (bust_cheevos_next_event(c->ra, &e)) {
		switch (e.kind) {
		case BUST_CHEEVOS_EV_LOGIN:
			bust_log("ra: logged in as %s", e.title);
			if (c->by_password) {
				kept_write(c->path, bust_cheevos_user(c->ra), bust_cheevos_token(c->ra));
			}
			break;
		case BUST_CHEEVOS_EV_LOGIN_FAILED:
			bust_errorf("ra: the login failed: %s\n", e.text);
			c->failed = true;
			notice_push(c, &e);
			break;
		case BUST_CHEEVOS_EV_GAME:
			bust_log("ra: the set of %s (game %u)", e.title, (unsigned)e.id);
			set_loaded(c);
			notice_push(c, &e);
			break;
		case BUST_CHEEVOS_EV_NO_GAME:
			bust_log("ra: this disc has no achievements: %s", e.text);
			c->no_set = true;
			notice_push(c, &e);
			break;
		case BUST_CHEEVOS_EV_UNLOCK:
			bust_log("ra: unlocked %u \"%s\" (%u points)", (unsigned)e.id, e.title, (unsigned)e.points);
			notice_push(c, &e);
			break;
		case BUST_CHEEVOS_EV_COMPLETED:
			bust_log("ra: every achievement earned");
			notice_push(c, &e);
			break;
		case BUST_CHEEVOS_EV_SERVER_ERROR:
			bust_errorf("ra: the server refused a request: %s\n", e.text);
			break;
		case BUST_CHEEVOS_EV_OFFLINE:
			bust_log("ra: the server does not answer; unlocks are kept and sent again");
			break;
		case BUST_CHEEVOS_EV_ONLINE:
			bust_log("ra: the server answers again");
			break;
		}
	}
}

bust_cheevos_app_state bust_cheevos_app_state_of(bust_cheevos_app const *const c)
{
	if (!c) {
		return BUST_CHEEVOS_APP_OFF;
	}
	if (c->out) {
		return BUST_CHEEVOS_APP_LOGGED_OUT;
	}
	if (!bust_cheevos_logged_in(c->ra)) {
		return c->failed ? BUST_CHEEVOS_APP_LOGIN_FAILED : BUST_CHEEVOS_APP_LOGGING_IN;
	}
	if (bust_cheevos_loaded(c->ra)) {
		return BUST_CHEEVOS_APP_READY;
	}
	return c->no_set ? BUST_CHEEVOS_APP_NO_SET : c->asked ? BUST_CHEEVOS_APP_LOADING : BUST_CHEEVOS_APP_NO_DISC;
}

void bust_cheevos_app_logout(bust_cheevos_app *const c)
{
	if (!c || c->out) {
		return;
	}
	bust_cheevos_logout(c->ra);
	remove(c->path);
	c->out = true;
	c->notice_count = 0;
	bust_log("ra: logged out, the kept login deleted");
}

void bust_cheevos_app_show(bust_cheevos_app *const c, u32 const id)
{
	static bust_cheevos_achievement list[256];
	int const n = c && bust_cheevos_loaded(c->ra) ? bust_cheevos_achievements(c->ra, list, 256) : 0;
	for (int i = 0; i < n && i < 256; i++) {
		if (list[i].id != id) {
			continue;
		}
		bust_cheevos_event e = { .kind = BUST_CHEEVOS_EV_UNLOCK, .id = id, .points = list[i].points };
		snprintf(e.title, sizeof(e.title), "%s", list[i].title);
		snprintf(e.text, sizeof(e.text), "%s", list[i].text);
		c->notice_count = 0;   /* the one asked for now, not behind an older one */
		notice_push(c, &e);
		c->notice_info[c->notice_first] = list[i].unlocked ? 1 : 2;
		return;
	}
}

int bust_cheevos_app_count(bust_cheevos_app *const c)
{
	return c && bust_cheevos_loaded(c->ra) ? bust_cheevos_achievements(c->ra, NULL, 0) : 0;
}

void bust_cheevos_app_serve(bust_cheevos_app *const c, bust_cheevos_game const *const g, bust_cheevos_round const *const r)
{
	if (c && c->asked) {
		bust_cheevos_map_serve(c->ra, g, r);
	}
}

void bust_cheevos_app_tick(bust_cheevos_app *const c, bust_cheevos_game const *const g, bust_cheevos_round const *const r)
{
	if (!c || !c->asked) {
		return;
	}
	bust_cheevos_map_serve(c->ra, g, r);
	if (bust_cheevos_loaded(c->ra)) {
		bust_cheevos_frame(c->ra);
		c->ticked = true;
	}
}

bool bust_cheevos_app_notice(bust_cheevos_app *const c, bust_cheevos_notice *const out)
{
	memset(out, 0, sizeof *out);
	if (!c || !c->notice_count) {
		return false;
	}
	bust_cheevos_event const *const e = &c->notices[c->notice_first];
	int const info = c->notice_info[c->notice_first];
	c->notice_first = (c->notice_first + 1) % 8;
	c->notice_count--;
	char (*const lines)[BUST_CHEEVOS_NOTICE] = out->lines;
	switch (e->kind) {
	case BUST_CHEEVOS_EV_UNLOCK:
		out->unlock = info == 0;
		char name[32], url[256];
		if (bust_cheevos_badge(c->ra, e->id, name, sizeof name, url, sizeof url)) {
			out->badge = bust_cheevos_badge_read(name, info == 2, &out->badge_w, &out->badge_h);
		}
		snprintf(lines[0], BUST_CHEEVOS_NOTICE, "%s", bust_tr_plain(info == 1 ? "EARNED" : info == 2 ? "NOT EARNED YET" : "ACHIEVEMENT UNLOCKED"));
		snprintf(lines[1], BUST_CHEEVOS_NOTICE, "%.60s (%u)", e->title, (unsigned)e->points);
		snprintf(lines[2], BUST_CHEEVOS_NOTICE, "%.71s", e->text);
		break;
	case BUST_CHEEVOS_EV_COMPLETED:
		snprintf(lines[0], BUST_CHEEVOS_NOTICE, "RETROACHIEVEMENTS");
		snprintf(lines[1], BUST_CHEEVOS_NOTICE, "%s", bust_tr_plain("EVERY ACHIEVEMENT EARNED"));
		break;
	case BUST_CHEEVOS_EV_GAME:
		snprintf(lines[0], BUST_CHEEVOS_NOTICE, "RETROACHIEVEMENTS");
		snprintf(lines[1], BUST_CHEEVOS_NOTICE, "%.71s", e->title);
		snprintf(lines[2], BUST_CHEEVOS_NOTICE, "%u %s", (unsigned)e->points, bust_tr_plain("ACHIEVEMENTS, CASUAL MODE"));
		break;
	case BUST_CHEEVOS_EV_NO_GAME:
		snprintf(lines[0], BUST_CHEEVOS_NOTICE, "RETROACHIEVEMENTS");
		snprintf(lines[1], BUST_CHEEVOS_NOTICE, "%s", bust_tr_plain("THIS DISC HAS NO ACHIEVEMENTS"));
		break;
	default:
		snprintf(lines[0], BUST_CHEEVOS_NOTICE, "RETROACHIEVEMENTS");
		snprintf(lines[1], BUST_CHEEVOS_NOTICE, "%s", bust_tr_plain("THE LOGIN FAILED"));
		snprintf(lines[2], BUST_CHEEVOS_NOTICE, "%.71s", e->text);
		break;
	}
	return true;
}
