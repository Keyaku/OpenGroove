/* cheevos.h — RetroAchievements: the original game's achievements earned in the engine, in casual mode.
 *
 * RetroAchievements lets a port use the original game's set as it is (docs.retroachievements.org "Recompilations and
 * decompilations"): its conditions are the server's, evaluated by rcheevos' rc_client (third_party/rcheevos) against
 * the console's memory. The engine has no console memory, so it serves one: the game writes the values the original kept
 * at the console's addresses (bust_cheevos_poke*) and rc_client reads them back. An address nothing declared (bust_cheevos_map)
 * reads as absent, which makes rc_client switch off the achievements that need it instead of judging them on zeros.
 * Hardcore is off and stays off; nothing is sent for leaderboards (hardcore only).
 *
 * The game is known by the hash of the player's own disc (bust_cheevos_hash: rcheevos' PlayStation recipe). The module makes
 * no connection itself: each request goes to the caller's `send`, whose answer comes back through bust_cheevos_answer on the
 * thread that runs the client. .claude/docs/engine/RETROACHIEVEMENTS.md.
 */
#ifndef BUST_CHEEVOS_H
#define BUST_CHEEVOS_H

#include <stddef.h>

#include "../util/bust_a_groove.h"

typedef struct bust_cheevos bust_cheevos;

/* One request to the server: a GET of `url`, or a POST of `post` (with `content_type`) when it is not NULL. The texts
 * live only for the call. */
typedef struct {
	char const *url;
	char const *post;
	char const *content_type;
	char const *user_agent;
} bust_cheevos_request;
typedef void bust_cheevos_send(void *ctx, u32 id, bust_cheevos_request const *req);

typedef enum {
	BUST_CHEEVOS_EV_LOGIN,         /* logged in: `title` the user's display name */
	BUST_CHEEVOS_EV_LOGIN_FAILED,  /* `text` why */
	BUST_CHEEVOS_EV_GAME,          /* the disc's set is loaded: `title` the game, `points` the achievements it has */
	BUST_CHEEVOS_EV_NO_GAME,       /* the disc has no set (an unknown hash), or the load failed: `text` why */
	BUST_CHEEVOS_EV_UNLOCK,        /* an achievement earned: `id`, `title`, `text` its description, `points` */
	BUST_CHEEVOS_EV_COMPLETED,     /* the set's last achievement earned */
	BUST_CHEEVOS_EV_SERVER_ERROR,  /* a request failed for good: `text` */
	BUST_CHEEVOS_EV_OFFLINE,       /* the server stopped answering; unlocks are kept and sent again */
	BUST_CHEEVOS_EV_ONLINE,
} bust_cheevos_event_kind;

enum { BUST_CHEEVOS_TITLE = 64, BUST_CHEEVOS_TEXT = 256 };
typedef struct {
	bust_cheevos_event_kind kind;
	u32 id;
	u32 points;
	char title[BUST_CHEEVOS_TITLE];
	char text[BUST_CHEEVOS_TEXT];
} bust_cheevos_event;

/* One achievement of the loaded set, for a list. */
typedef struct {
	u32 id;
	u32 points;
	bool unlocked;
	bool unsupported;   /* it reads an address the engine does not serve */
	char title[BUST_CHEEVOS_TITLE];
	char text[BUST_CHEEVOS_TEXT];
} bust_cheevos_achievement;

/* The RetroAchievements hash of a PlayStation disc: the MD5 of its boot file's name (SYSTEM.CNF's BOOT line without
 * `cdrom:\` and `;1`) followed by the executable, header included, as far as the header says (`exe`, `n`: the file).
 * Written as 32 hexadecimal digits and a NUL. False when the file is not a PS-X EXE or is cut short. */
bool bust_cheevos_hash(char const *boot_name, u8 const *exe, size_t n, char out[33]);

/* The User-Agent every request carries: "OpenGroove/<numeric version> (<os>) <rcheevos' clause>". `version` is the
 * build's (a leading `v` and anything after the numbers dropped; "0" when it has none). */
bust_cheevos *bust_cheevos_open(char const *version, char const *os, bust_cheevos_send *send, void *ctx);
void bust_cheevos_close(bust_cheevos *ra);
char const *bust_cheevos_user_agent(bust_cheevos const *ra);
/* Another server than retroachievements.org ("https://host", "http://host:port"): a test's, or a mirror's. */
void bust_cheevos_set_host(bust_cheevos *ra, char const *host);

/* The answer to request `id`: the HTTP status and body; status 0 when no answer came (no connection). */
void bust_cheevos_answer(bust_cheevos *ra, u32 id, int http_status, char const *body, size_t n);

/* Logging in: by password once (the answer's token is the thing to keep: bust_cheevos_token), by the kept token after. */
void bust_cheevos_login_password(bust_cheevos *ra, char const *user, char const *password);
void bust_cheevos_login_token(bust_cheevos *ra, char const *user, char const *token);
void bust_cheevos_logout(bust_cheevos *ra);
bool bust_cheevos_logged_in(bust_cheevos const *ra);
char const *bust_cheevos_user(bust_cheevos const *ra);    /* "" when logged out */
char const *bust_cheevos_token(bust_cheevos const *ra);

/* The set of the disc with this hash loaded (after a login); bust_cheevos_unload drops it. */
void bust_cheevos_load(bust_cheevos *ra, char const hash[33]);
void bust_cheevos_unload(bust_cheevos *ra);
bool bust_cheevos_loaded(bust_cheevos const *ra);

/* The console's memory. Addresses are the console's own (0x80010000: main RAM through any of its mirrors;
 * 0x1F800000: the scratchpad). bust_cheevos_map declares a range as served (zero until poked); pokes outside a served range
 * declare it too. Multi-byte values are little-endian, as the console's. */
void bust_cheevos_map(bust_cheevos *ra, u32 address, u32 n);
void bust_cheevos_poke(bust_cheevos *ra, u32 address, void const *bytes, u32 n);
void bust_cheevos_poke8(bust_cheevos *ra, u32 address, u8 v);
void bust_cheevos_poke16(bust_cheevos *ra, u32 address, u16 v);
void bust_cheevos_poke32(bust_cheevos *ra, u32 address, u32 v);
/* What rc_client would read: the bytes served from `address` on, counted (fewer than `n` at the first unserved one). */
u32 bust_cheevos_peek(bust_cheevos const *ra, u32 address, u8 *out, u32 n);

/* One frame of the console's game passed (its 50 or 60 a second, not the drawn ones): the conditions are judged. */
void bust_cheevos_frame(bust_cheevos *ra);
/* While no frame passes (a pause, a menu outside the game): the client's own upkeep (pings, retries). */
void bust_cheevos_idle(bust_cheevos *ra);

/* The next event, oldest first; false when none waits. */
bool bust_cheevos_next_event(bust_cheevos *ra, bust_cheevos_event *out);

/* The loaded set's achievements, at most `max` of them written; the whole count returned. */
int bust_cheevos_achievements(bust_cheevos *ra, bust_cheevos_achievement *out, int max);
/* The picture of achievement `id` of the loaded set: the server's name for it and its address; false without one. */
bool bust_cheevos_badge(bust_cheevos const *ra, u32 id, char *name, size_t name_size, char *url, size_t url_size);

#endif
