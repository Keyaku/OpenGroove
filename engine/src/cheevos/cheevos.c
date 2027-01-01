/* cheevos.c — see cheevos.h. */
#include "cheevos.h"

#if defined(BUST_CHEEVOS)
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rc_client.h"
#include "rc_consoles.h"
#include "rhash/md5.h"

/* The console's memory as RetroAchievements numbers it (rcheevos' consoleinfo.c, PlayStation): main RAM at 0, 2 MiB, then
 * the scratchpad's 1 KiB. Kept as 4 KiB pages made when first declared, each with a bit a byte: served or not. */
enum {
	RA_MAIN = 0x200000,
	RA_SCRATCH = 0x400,
	RA_SIZE = RA_MAIN + RA_SCRATCH,
	RA_PAGE = 0x1000,
	RA_PAGES = (RA_SIZE + RA_PAGE - 1) / RA_PAGE,
	RA_PENDING = 16,
	RA_EVENTS = 32,
	/* rc_client's own entry in a set while the server does not know the client's User-Agent ("Unknown Emulator", its
	 * RC_CLIENT_ACHIEVEMENT_WARNING_ID): told to the player as it fires, never listed or counted as an achievement */
	RA_WARNING_ID = 101000001,
};

typedef struct {
	u8 bytes[RA_PAGE];
	u8 served[RA_PAGE / 8];
} ra_page;

typedef struct {
	u32 id;   /* 0: free */
	rc_client_server_callback_t callback;
	void *data;
} ra_pending;

struct bust_cheevos {
	rc_client_t *client;
	bust_cheevos_send *send;
	void *ctx;
	u32 next_id;
	ra_pending pending[RA_PENDING];
	ra_page *pages[RA_PAGES];
	bust_cheevos_event events[RA_EVENTS];
	int event_first, event_count;
	char agent[160];
};

bool bust_cheevos_hash(char const *const boot_name, u8 const *const exe, size_t const n, char out[33])
{
	out[0] = 0;
	if (n < 0x800 || memcmp(exe, "PS-X EXE", 8) != 0) {
		return false;
	}
	size_t const size = (size_t)rd32(exe + 28) + 0x800;
	if (size > n) {
		return false;
	}
	md5_state_t md5;
	md5_byte_t digest[16];
	md5_init(&md5);
	md5_append(&md5, (md5_byte_t const *)boot_name, (int)strlen(boot_name));
	md5_append(&md5, exe, (int)size);
	md5_finish(&md5, digest);
	for (int i = 0; i < 16; i++) {
		snprintf(out + 2 * i, 3, "%02x", digest[i]);
	}
	return true;
}

/* A console address as RetroAchievements' offset; RA_SIZE when it is neither main RAM (KUSEG, KSEG0 or KSEG1, with its
 * mirrors up to 8 MiB) nor the scratchpad. */
static u32 ra_offset(u32 const address)
{
	u32 const physical = address & 0x1FFFFFFFu;
	if (physical < 0x800000) {
		return physical & (RA_MAIN - 1);
	}
	if (physical >= 0x1F800000u && physical < 0x1F800000u + RA_SCRATCH) {
		return RA_MAIN + (physical - 0x1F800000u);
	}
	return RA_SIZE;
}

static ra_page *ra_page_at(bust_cheevos *const ra, u32 const offset)
{
	ra_page **const slot = &ra->pages[offset / RA_PAGE];
	if (!*slot) {
		*slot = calloc(1, sizeof(ra_page));
	}
	return *slot;
}

static void ra_put(bust_cheevos *const ra, u32 const address, u8 const *const bytes, u32 const n)
{
	u32 const first = ra_offset(address);
	u32 const end = first < RA_MAIN ? RA_MAIN : RA_SIZE;   /* a range stops at its own memory's end */
	for (u32 i = 0; i < n && first + i < end; i++) {
		u32 const o = first + i;
		ra_page *const p = ra_page_at(ra, o);
		if (!p) {
			return;
		}
		u32 const k = o % RA_PAGE;
		p->served[k / 8] |= (u8)(1u << (k % 8));
		if (bytes) {
			p->bytes[k] = bytes[i];
		}
	}
}

void bust_cheevos_map(bust_cheevos *const ra, u32 const address, u32 const n)
{
	ra_put(ra, address, NULL, n);
}

void bust_cheevos_poke(bust_cheevos *const ra, u32 const address, void const *const bytes, u32 const n)
{
	ra_put(ra, address, bytes, n);
}

void bust_cheevos_poke8(bust_cheevos *const ra, u32 const address, u8 const v)
{
	ra_put(ra, address, &v, 1);
}

void bust_cheevos_poke16(bust_cheevos *const ra, u32 const address, u16 const v)
{
	u8 b[2];
	wr16(b, v);
	ra_put(ra, address, b, 2);
}

void bust_cheevos_poke32(bust_cheevos *const ra, u32 const address, u32 const v)
{
	u8 b[4];
	wr32(b, v);
	ra_put(ra, address, b, 4);
}

/* The bytes served from RetroAchievements' offset `o` on. */
static u32 ra_read(bust_cheevos const *const ra, u32 const o, u8 *const out, u32 const n)
{
	u32 got = 0;
	for (; got < n && o + got < RA_SIZE; got++) {
		ra_page const *const p = ra->pages[(o + got) / RA_PAGE];
		u32 const k = (o + got) % RA_PAGE;
		if (!p || !(p->served[k / 8] & (1u << (k % 8)))) {
			break;
		}
		out[got] = p->bytes[k];
	}
	return got;
}

u32 bust_cheevos_peek(bust_cheevos const *const ra, u32 const address, u8 *const out, u32 const n)
{
	u32 const o = ra_offset(address);
	if (o >= RA_SIZE) {
		return 0;
	}
	u32 const room = (o < RA_MAIN ? RA_MAIN : RA_SIZE) - o;
	return ra_read(ra, o, out, n < room ? n : room);
}

static uint32_t RC_CCONV ra_read_memory(uint32_t const address, uint8_t *const buffer, uint32_t const n, rc_client_t *const client)
{
	bust_cheevos const *const ra = rc_client_get_userdata(client);
	return address < RA_SIZE ? ra_read(ra, address, buffer, n) : 0;
}

static void RC_CCONV ra_server_call(rc_api_request_t const *const request, rc_client_server_callback_t const callback,
	void *const data, rc_client_t *const client)
{
	bust_cheevos *const ra = rc_client_get_userdata(client);
	for (int i = 0; i < RA_PENDING; i++) {
		ra_pending *const p = &ra->pending[i];
		if (!p->id) {
			if (!++ra->next_id) {
				ra->next_id = 1;
			}
			p->id = ra->next_id;
			p->callback = callback;
			p->data = data;
			bust_cheevos_request const req = { request->url, request->post_data, request->content_type, ra->agent };
			ra->send(ra->ctx, p->id, &req);
			return;
		}
	}
	/* more requests in flight than the table holds: answered as a failure the client tries again */
	rc_api_server_response_t const none = { "", 0, RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR };
	callback(&none, data);
}

void bust_cheevos_answer(bust_cheevos *const ra, u32 const id, int const http_status, char const *const body, size_t const n)
{
	for (int i = 0; i < RA_PENDING; i++) {
		ra_pending *const p = &ra->pending[i];
		if (p->id == id && id) {
			ra_pending const taken = *p;
			p->id = 0;
			rc_api_server_response_t const response = { body ? body : "", body ? n : 0,
				http_status ? http_status : RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR };
			taken.callback(&response, taken.data);
			return;
		}
	}
}

static bust_cheevos_event *ra_event(bust_cheevos *const ra, bust_cheevos_event_kind const kind)
{
	if (ra->event_count == RA_EVENTS) {   /* nobody reads them: the oldest goes */
		ra->event_first = (ra->event_first + 1) % RA_EVENTS;
		ra->event_count--;
	}
	bust_cheevos_event *const e = &ra->events[(ra->event_first + ra->event_count++) % RA_EVENTS];
	memset(e, 0, sizeof(*e));
	e->kind = kind;
	return e;
}

static void ra_text(char *const out, size_t const size, char const *const text)
{
	snprintf(out, size, "%s", text ? text : "");
}

bool bust_cheevos_next_event(bust_cheevos *const ra, bust_cheevos_event *const out)
{
	if (!ra->event_count) {
		return false;
	}
	*out = ra->events[ra->event_first];
	ra->event_first = (ra->event_first + 1) % RA_EVENTS;
	ra->event_count--;
	return true;
}

static void RC_CCONV ra_on_event(rc_client_event_t const *const event, rc_client_t *const client)
{
	bust_cheevos *const ra = rc_client_get_userdata(client);
	switch (event->type) {
	case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED: {
		bust_cheevos_event *const e = ra_event(ra, BUST_CHEEVOS_EV_UNLOCK);
		e->id = event->achievement->id;
		e->points = event->achievement->points;
		ra_text(e->title, sizeof(e->title), event->achievement->title);
		ra_text(e->text, sizeof(e->text), event->achievement->description);
		break;
	}
	case RC_CLIENT_EVENT_GAME_COMPLETED:
		ra_event(ra, BUST_CHEEVOS_EV_COMPLETED);
		break;
	case RC_CLIENT_EVENT_SERVER_ERROR:
		ra_text(ra_event(ra, BUST_CHEEVOS_EV_SERVER_ERROR)->text, BUST_CHEEVOS_TEXT, event->server_error->error_message);
		break;
	case RC_CLIENT_EVENT_DISCONNECTED:
		ra_event(ra, BUST_CHEEVOS_EV_OFFLINE);
		break;
	case RC_CLIENT_EVENT_RECONNECTED:
		ra_event(ra, BUST_CHEEVOS_EV_ONLINE);
		break;
	default:   /* leaderboards (hardcore only), the indicators and the hardcore reset: nothing of the engine's */
		break;
	}
}

static void RC_CCONV ra_on_log(char const *const message, rc_client_t const *const client)
{
	(void)client;
	bust_log("ra: %s", message);
}

bust_cheevos *bust_cheevos_open(char const *version, char const *const os, bust_cheevos_send *const send, void *const ctx)
{
	bust_cheevos *const ra = calloc(1, sizeof(*ra));
	if (!ra) {
		return NULL;
	}
	ra->send = send;
	ra->ctx = ctx;
	ra->client = rc_client_create(ra_read_memory, ra_server_call);
	if (!ra->client) {
		free(ra);
		return NULL;
	}
	rc_client_set_userdata(ra->client, ra);
	rc_client_set_hardcore_enabled(ra->client, 0);   /* a port plays in casual mode only */
	rc_client_set_event_handler(ra->client, ra_on_event);
	char const *const verbose = getenv("BUST_RA_LOG");   /* the client's own account of what it does, for a trace */
	rc_client_enable_logging(ra->client, verbose && *verbose && *verbose != '0' ? RC_CLIENT_LOG_LEVEL_VERBOSE : RC_CLIENT_LOG_LEVEL_WARN, ra_on_log);

	char number[32] = "";
	if (version && (*version == 'v' || *version == 'V')) {
		version++;
	}
	size_t k = 0;
	for (; version && k + 1 < sizeof(number) && (isdigit((unsigned char)version[k]) || version[k] == '.'); k++) {
		number[k] = version[k];
	}
	while (k && number[k - 1] == '.') {
		k--;
	}
	number[k] = 0;
	char clause[64] = "";
	rc_client_get_user_agent_clause(ra->client, clause, sizeof(clause));
	snprintf(ra->agent, sizeof(ra->agent), "OpenGroove/%s (%s) %s", number[0] ? number : "0", os && *os ? os : "Unknown", clause);
	return ra;
}

void bust_cheevos_close(bust_cheevos *const ra)
{
	if (!ra) {
		return;
	}
	rc_client_destroy(ra->client);
	for (int i = 0; i < RA_PAGES; i++) {
		free(ra->pages[i]);
	}
	free(ra);
}

char const *bust_cheevos_user_agent(bust_cheevos const *const ra)
{
	return ra->agent;
}

void bust_cheevos_set_host(bust_cheevos *const ra, char const *const host)
{
	rc_client_set_host(ra->client, host);
}

static void RC_CCONV ra_on_login(int const result, char const *const error, rc_client_t *const client, void *const userdata)
{
	bust_cheevos *const ra = userdata;
	if (result == RC_OK) {
		rc_client_user_t const *const user = rc_client_get_user_info(client);
		ra_text(ra_event(ra, BUST_CHEEVOS_EV_LOGIN)->title, BUST_CHEEVOS_TITLE, user ? user->display_name : "");
	} else {
		ra_text(ra_event(ra, BUST_CHEEVOS_EV_LOGIN_FAILED)->text, BUST_CHEEVOS_TEXT, error);
	}
}

void bust_cheevos_login_password(bust_cheevos *const ra, char const *const user, char const *const password)
{
	rc_client_begin_login_with_password(ra->client, user, password, ra_on_login, ra);
}

void bust_cheevos_login_token(bust_cheevos *const ra, char const *const user, char const *const token)
{
	rc_client_begin_login_with_token(ra->client, user, token, ra_on_login, ra);
}

void bust_cheevos_logout(bust_cheevos *const ra)
{
	rc_client_logout(ra->client);
}

bool bust_cheevos_logged_in(bust_cheevos const *const ra)
{
	return rc_client_get_user_info(ra->client) != NULL;
}

char const *bust_cheevos_user(bust_cheevos const *const ra)
{
	rc_client_user_t const *const user = rc_client_get_user_info(ra->client);
	return user && user->username ? user->username : "";
}

char const *bust_cheevos_token(bust_cheevos const *const ra)
{
	rc_client_user_t const *const user = rc_client_get_user_info(ra->client);
	return user && user->token ? user->token : "";
}

static void RC_CCONV ra_on_load(int const result, char const *const error, rc_client_t *const client, void *const userdata)
{
	bust_cheevos *const ra = userdata;
	rc_client_game_t const *const game = rc_client_get_game_info(client);
	if (result == RC_OK && game) {
		bust_cheevos_event *const e = ra_event(ra, BUST_CHEEVOS_EV_GAME);
		rc_client_user_game_summary_t summary;
		rc_client_get_user_game_summary(client, &summary);
		e->id = game->id;
		e->points = summary.num_core_achievements;
		ra_text(e->title, sizeof(e->title), game->title);
	} else {
		ra_text(ra_event(ra, BUST_CHEEVOS_EV_NO_GAME)->text, BUST_CHEEVOS_TEXT, error);
	}
}

void bust_cheevos_load(bust_cheevos *const ra, char const hash[33])
{
	rc_client_begin_load_game(ra->client, hash, ra_on_load, ra);
}

void bust_cheevos_unload(bust_cheevos *const ra)
{
	rc_client_unload_game(ra->client);
}

bool bust_cheevos_loaded(bust_cheevos const *const ra)
{
	return rc_client_is_game_loaded(ra->client) != 0;
}

void bust_cheevos_frame(bust_cheevos *const ra)
{
	rc_client_do_frame(ra->client);
}

void bust_cheevos_idle(bust_cheevos *const ra)
{
	rc_client_idle(ra->client);
}

int bust_cheevos_achievements(bust_cheevos *const ra, bust_cheevos_achievement *const out, int const max)
{
	rc_client_achievement_list_t *const list = rc_client_create_achievement_list(ra->client,
		RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
	if (!list) {
		return 0;
	}
	int n = 0;
	for (u32 b = 0; b < list->num_buckets; b++) {
		for (u32 i = 0; i < list->buckets[b].num_achievements; i++) {
			rc_client_achievement_t const *const a = list->buckets[b].achievements[i];
			if (a->id == RA_WARNING_ID || n++ >= max) {
				continue;
			}
			bust_cheevos_achievement *const o = &out[n - 1];
			o->id = a->id;
			o->points = a->points;
			o->unlocked = a->unlocked != RC_CLIENT_ACHIEVEMENT_UNLOCKED_NONE;
			o->unsupported = a->state == RC_CLIENT_ACHIEVEMENT_STATE_DISABLED;
			ra_text(o->title, sizeof(o->title), a->title);
			ra_text(o->text, sizeof(o->text), a->description);
		}
	}
	rc_client_destroy_achievement_list(list);
	return n;
}

bool bust_cheevos_badge(bust_cheevos const *const ra, u32 const id, char *const name, size_t const name_size, char *const url, size_t const url_size)
{
	rc_client_achievement_t const *const a = ra ? rc_client_get_achievement_info(ra->client, id) : NULL;
	if (!a || !a->badge_name[0] || !a->badge_url || strlen(a->badge_name) >= name_size || strlen(a->badge_url) >= url_size) {
		return false;
	}
	snprintf(name, name_size, "%s", a->badge_name);
	snprintf(url, url_size, "%s", a->badge_url);
	return true;
}
#else
/* Built without RetroAchievements: no client opens, and every call on none does nothing. */
bool bust_cheevos_hash(char const *const boot_name, u8 const *const exe, size_t const n, char out[33])
{
	(void)boot_name; (void)exe; (void)n;
	out[0] = 0;
	return false;
}
bust_cheevos *bust_cheevos_open(char const *const version, char const *const os, bust_cheevos_send *const send, void *const ctx)
{
	(void)version; (void)os; (void)send; (void)ctx;
	return NULL;
}
void bust_cheevos_close(bust_cheevos *const ra) { (void)ra; }
char const *bust_cheevos_user_agent(bust_cheevos const *const ra) { (void)ra; return ""; }
void bust_cheevos_set_host(bust_cheevos *const ra, char const *const host) { (void)ra; (void)host; }
void bust_cheevos_answer(bust_cheevos *const ra, u32 const id, int const http_status, char const *const body, size_t const n)
{
	(void)ra; (void)id; (void)http_status; (void)body; (void)n;
}
void bust_cheevos_login_password(bust_cheevos *const ra, char const *const user, char const *const password) { (void)ra; (void)user; (void)password; }
void bust_cheevos_login_token(bust_cheevos *const ra, char const *const user, char const *const token) { (void)ra; (void)user; (void)token; }
void bust_cheevos_logout(bust_cheevos *const ra) { (void)ra; }
bool bust_cheevos_logged_in(bust_cheevos const *const ra) { (void)ra; return false; }
char const *bust_cheevos_user(bust_cheevos const *const ra) { (void)ra; return ""; }
char const *bust_cheevos_token(bust_cheevos const *const ra) { (void)ra; return ""; }
void bust_cheevos_load(bust_cheevos *const ra, char const hash[33]) { (void)ra; (void)hash; }
void bust_cheevos_unload(bust_cheevos *const ra) { (void)ra; }
bool bust_cheevos_loaded(bust_cheevos const *const ra) { (void)ra; return false; }
void bust_cheevos_map(bust_cheevos *const ra, u32 const address, u32 const n) { (void)ra; (void)address; (void)n; }
void bust_cheevos_poke(bust_cheevos *const ra, u32 const address, void const *const bytes, u32 const n) { (void)ra; (void)address; (void)bytes; (void)n; }
void bust_cheevos_poke8(bust_cheevos *const ra, u32 const address, u8 const v) { (void)ra; (void)address; (void)v; }
void bust_cheevos_poke16(bust_cheevos *const ra, u32 const address, u16 const v) { (void)ra; (void)address; (void)v; }
void bust_cheevos_poke32(bust_cheevos *const ra, u32 const address, u32 const v) { (void)ra; (void)address; (void)v; }
u32 bust_cheevos_peek(bust_cheevos const *const ra, u32 const address, u8 *const out, u32 const n) { (void)ra; (void)address; (void)out; (void)n; return 0; }
void bust_cheevos_frame(bust_cheevos *const ra) { (void)ra; }
void bust_cheevos_idle(bust_cheevos *const ra) { (void)ra; }
bool bust_cheevos_next_event(bust_cheevos *const ra, bust_cheevos_event *const out) { (void)ra; (void)out; return false; }
int bust_cheevos_achievements(bust_cheevos *const ra, bust_cheevos_achievement *const out, int const max) { (void)ra; (void)out; (void)max; return 0; }
bool bust_cheevos_badge(bust_cheevos const *const ra, u32 const id, char *const name, size_t const name_size, char *const url, size_t const url_size)
{
	(void)ra; (void)id; (void)name; (void)name_size; (void)url; (void)url_size;
	return false;
}
#endif
