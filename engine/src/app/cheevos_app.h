/* cheevos_app.h — RetroAchievements in the running game: the login kept beside the settings, the disc's set, the
 * requests, and what to tell the player (cheevos/cheevos.h, .claude/docs/engine/RETROACHIEVEMENTS.md "The app").
 *
 * `cheevos.txt` beside the settings file holds the user's name and the token a login returned ("user NAME" and
 * "token TOKEN", a line each; the password is never kept), readable by the user alone. A run with that file logs in by
 * the token; the page's LOG IN (cheevos_page.h) or `--ra-login USER` (BUST_RA_PASSWORD) logs in by password and writes
 * it. Once logged in, the set of the running disc is asked for by the disc's hash.
 */
#ifndef BUST_APP_CHEEVOS_APP_H
#define BUST_APP_CHEEVOS_APP_H

#include "../cheevos/cheevos.h"
#include "../format/assets.h"
#include "cheevos_map.h"

typedef struct bust_cheevos_app bust_cheevos_app;

enum { BUST_CHEEVOS_NOTICE = 72 };

/* NULL when there is nothing to do (no kept login and no `login_user`) or no HTTPS client on this system (logged).
 * `settings_path` is the settings file's (the kept login sits beside it); `version` the build's. `login_user` with
 * `login_password` logs in by password (the command line's, or the page's when no client runs yet). */
bust_cheevos_app *bust_cheevos_app_start(char const *settings_path, char const *version, char const *login_user, char const *login_password);
/* A login by password on a client that has none (logged out, or its login failed); what it returns is kept as the start's. */
void bust_cheevos_app_login(bust_cheevos_app *c, char const *user, char const *password);
void bust_cheevos_app_stop(bust_cheevos_app *c);

/* One pass of the game: the answers that arrived, the set asked for once the disc's executable is there (`assets`,
 * NULL before a disc is in), and the console's frames that passed since the last call at `hz` a second. */
void bust_cheevos_app_pass(bust_cheevos_app *c, bust_assets *assets, u64 now_micros, int hz);

/* The console's memory as the game has it now (cheevos_map.h); either part may be NULL (left as it stands). Nothing is
 * written before the set is asked for (the edition's addresses are the disc's). */
void bust_cheevos_app_serve(bust_cheevos_app *c, bust_cheevos_game const *g, bust_cheevos_round const *r);
/* A tick of a round passed, one frame of the console's game: the memory served and the frame judged at once. While ticks
 * come the pass counts no frames of its own by the clock. */
void bust_cheevos_app_tick(bust_cheevos_app *c, bust_cheevos_game const *g, bust_cheevos_round const *r);

/* The next thing to show the player: up to three lines (empty ones unused); false when nothing waits. */
typedef struct {
	char lines[3][BUST_CHEEVOS_NOTICE];
	bool unlock;      /* an achievement was just earned: heard too (ui_sounds.h bust_ui_sound_unlock) */
	u8 *badge;        /* its picture, RGBA badge_w x badge_h, the caller's to free with bust_free; NULL: none kept */
	int badge_w, badge_h;
} bust_cheevos_notice;
bool bust_cheevos_app_notice(bust_cheevos_app *c, bust_cheevos_notice *out);

/* The loaded set's achievements counted; 0 while none is loaded. */
int bust_cheevos_app_count(bust_cheevos_app *c);

/* Where the login and the disc's set stand, for the game's page (cheevos_page.h). */
typedef enum {
	BUST_CHEEVOS_APP_OFF,           /* nothing started: no kept login, or no HTTPS client on this system */
	BUST_CHEEVOS_APP_LOGGING_IN,
	BUST_CHEEVOS_APP_LOGIN_FAILED,
	BUST_CHEEVOS_APP_LOGGED_OUT,    /* by the player, this run */
	BUST_CHEEVOS_APP_NO_DISC,       /* logged in, no disc to ask a set for yet */
	BUST_CHEEVOS_APP_LOADING,       /* the set asked for */
	BUST_CHEEVOS_APP_NO_SET,        /* the disc has none */
	BUST_CHEEVOS_APP_READY,
} bust_cheevos_app_state;
bust_cheevos_app_state bust_cheevos_app_state_of(bust_cheevos_app const *c);

/* Logs out and deletes the kept login; the set goes with it. */
void bust_cheevos_app_logout(bust_cheevos_app *c);

/* Achievement `id` of the loaded set as the next notice: whether it is earned, its title and points, its description. */
void bust_cheevos_app_show(bust_cheevos_app *c, u32 id);

/* The client, for the game's memory map (bust_cheevos_poke*). */
bust_cheevos *bust_cheevos_app_client(bust_cheevos_app *c);

#endif
