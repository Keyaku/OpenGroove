/* test_cheevos.c — RetroAchievements (src/cheevos/cheevos.h) against a canned server.
 *
 * The disc's hash is rcheevos' PlayStation recipe (the name, then the executable as far as its header says); the served
 * memory answers only for what was declared, through main RAM's mirrors and the scratchpad; the User-Agent has the
 * port's shape. Then a session: a login by password gives the token, the set of the hash loads, an achievement whose
 * address is served unlocks when its condition holds and is sent as a casual unlock (`h=0`, never `h=1`), one whose
 * address nothing serves is switched off, and no request ever asks for hardcore.
 */
#include <stdio.h>
#include <string.h>

#include "../src/cheevos/cheevos.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

/* The canned server: each request kept, answered at once by the request's `r=` action. */
static bust_cheevos *ra;
static char log_text[8192];
static int hardcore_asked, casual_unlocks;
static bool offline;

static void sent(void *ctx, u32 const id, bust_cheevos_request const *const req)
{
	(void)ctx;
	char const *const q = req->post ? req->post : req->url;
	snprintf(log_text + strlen(log_text), sizeof(log_text) - strlen(log_text), "%s\n", q);
	if (strncmp(req->user_agent, "OpenGroove/", 11) != 0) {
		failures++;
	}
	if (strstr(q, "h=1")) {
		hardcore_asked++;
	}
	char const *body = "{\"Success\":true}";
	if (offline) {
		bust_cheevos_answer(ra, id, 0, NULL, 0);
		return;
	}
	if (strstr(q, "r=login2")) {
		body = strstr(q, "p=wrong") ? "{\"Success\":false,\"Error\":\"Invalid User/Password combination. Please try again\",\"Status\":401,\"Code\":\"invalid_credentials\"}"
			: "{\"Success\":true,\"User\":\"Player\",\"AvatarUrl\":\"http://server/UserPic/Player.png\",\"Token\":\"TOKEN123\",\"Score\":0,\"SoftcoreScore\":10,\"Messages\":0}";
	} else if (strstr(q, "r=achievementsets")) {
		body = strstr(q, "m=00000000000000000000000000000000") ? "{\"Success\":true,\"GameId\":0,\"Title\":\"Unknown\",\"ConsoleId\":0,\"Sets\":[]}"
			: "{\"Success\":true,\"GameId\":4242,\"Title\":\"Sample\",\"ConsoleId\":12,\"ImageIconUrl\":\"http://server/Images/1.png\","
			"\"RichPresenceGameId\":4242,\"RichPresencePatch\":\"\",\"Sets\":[{\"AchievementSetId\":1,\"GameId\":4242,\"Title\":null,"
			"\"Type\":\"core\",\"ImageIconUrl\":\"http://server/Images/1.png\",\"Achievements\":["
			"{\"ID\":101,\"Title\":\"Served\",\"Description\":\"The byte is 5\",\"Flags\":3,\"Points\":10,\"MemAddr\":\"0xH0d1234=5\","
			"\"Author\":\"A\",\"BadgeName\":\"00001\",\"Created\":1367266583,\"Modified\":1376929305},"
			"{\"ID\":102,\"Title\":\"Not served\",\"Description\":\"Nothing answers there\",\"Flags\":3,\"Points\":5,\"MemAddr\":\"0xH0e0000=0\","
			"\"Author\":\"A\",\"BadgeName\":\"00002\",\"Created\":1367266583,\"Modified\":1376929305},"
			"{\"ID\":103,\"Title\":\"Word\",\"Description\":\"The word is 0x1234\",\"Flags\":3,\"Points\":5,\"MemAddr\":\"0x 0d1240=4660\","
			"\"Author\":\"A\",\"BadgeName\":\"00003\",\"Created\":1367266583,\"Modified\":1376929305}"
			"],\"Leaderboards\":[]}]}";
	} else if (strstr(q, "r=awardachievement")) {
		if (strstr(q, "h=0")) {
			casual_unlocks++;
		}
		body = "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":20,\"AchievementID\":101,\"AchievementsRemaining\":2}";
	}
	bust_cheevos_answer(ra, id, 200, body, strlen(body));
}

static bool next(bust_cheevos_event_kind const kind, bust_cheevos_event *const e)
{
	while (bust_cheevos_next_event(ra, e)) {
		if (e->kind == kind) {
			return true;
		}
	}
	return false;
}

int main(void)
{
#if !defined(BUST_CHEEVOS)
	printf("test_cheevos: built without RetroAchievements: skipped\nOK\n");
	return 0;
#else
	/* the hash: a made-up executable of two sectors after its header, a third the header does not count */
	static u8 exe[0x800 + 0x1800];
	memcpy(exe, "PS-X EXE", 8);
	wr32(exe + 28, 0x1000);
	for (size_t i = 0x800; i < sizeof(exe); i++) {
		exe[i] = (u8)(i * 7);
	}
	char hash[33], again[33];
	CHECK(bust_cheevos_hash("SLXX_000.00", exe, sizeof(exe), hash) && !strcmp(hash, "249d7b1453910f9ad0bb590aa9c36f46"), "the hash is MD5(name + header + body): %s", hash);
	exe[0x800 + 0x1000] ^= 0xFF;   /* past the size the header gives */
	CHECK(bust_cheevos_hash("SLXX_000.00", exe, sizeof(exe), again) && !strcmp(hash, again), "the bytes past the header's size are not hashed");
	exe[0x800] ^= 0xFF;
	CHECK(bust_cheevos_hash("SLXX_000.00", exe, sizeof(exe), again) && strcmp(hash, again) != 0, "the executable is hashed");
	exe[0x800] ^= 0xFF;
	CHECK(bust_cheevos_hash("SLXX_000.01", exe, sizeof(exe), again) && strcmp(hash, again) != 0, "the name is hashed");
	CHECK(!bust_cheevos_hash("SLXX_000.00", exe, 0x800 + 0xFFF, again), "a cut file has no hash");
	ra = bust_cheevos_open("v0.6.0-12-gabcdef", "Linux", sent, NULL);
	CHECK(ra != NULL, "the client opens");
	CHECK(!strncmp(bust_cheevos_user_agent(ra), "OpenGroove/0.6.0 (Linux) rcheevos/", 34), "the User-Agent: %s", bust_cheevos_user_agent(ra));

	/* the memory: served only where declared, the mirrors one memory, the scratchpad after main RAM */
	u8 b[4];
	CHECK(bust_cheevos_peek(ra, 0x800D1234u, b, 1) == 0, "nothing is served before it is declared");
	bust_cheevos_map(ra, 0x800D1234u, 1);
	CHECK(bust_cheevos_peek(ra, 0x800D1234u, b, 2) == 1 && b[0] == 0, "a declared byte reads zero, the next one is absent");
	bust_cheevos_poke32(ra, 0x800D1240u, 0xAABBCCDDu);
	CHECK(bust_cheevos_peek(ra, 0x000D1240u, b, 4) == 4 && b[0] == 0xDD && b[3] == 0xAA, "little-endian, through KUSEG");
	CHECK(bust_cheevos_peek(ra, 0xA02D1240u, b, 4) == 4 && b[1] == 0xCC, "through KSEG1 and a mirror");
	bust_cheevos_poke8(ra, 0x1F800010u, 7);
	CHECK(bust_cheevos_peek(ra, 0x1F800010u, b, 1) == 1 && b[0] == 7, "the scratchpad");
	CHECK(bust_cheevos_peek(ra, 0x1F000000u, b, 1) == 0 && bust_cheevos_peek(ra, 0x801FFFFFu, b, 1) == 0, "nothing elsewhere");
	bust_cheevos_poke16(ra, 0x801FFFFFu, 0x0102);
	CHECK(bust_cheevos_peek(ra, 0x801FFFFFu, b, 2) == 1 && b[0] == 2, "the last byte of main RAM");
	CHECK(bust_cheevos_peek(ra, 0x1F800000u, b, 1) == 0, "a value across main RAM's end does not reach the scratchpad");

	bust_cheevos_event e;
	bust_cheevos_login_password(ra, "Player", "wrong");
	CHECK(next(BUST_CHEEVOS_EV_LOGIN_FAILED, &e) && e.text[0], "a wrong password is refused with the server's reason");
	CHECK(!bust_cheevos_logged_in(ra), "not logged in after a refusal");
	bust_cheevos_login_password(ra, "Player", "secret");
	CHECK(next(BUST_CHEEVOS_EV_LOGIN, &e) && !strcmp(e.title, "Player"), "a login");
	CHECK(bust_cheevos_logged_in(ra) && !strcmp(bust_cheevos_user(ra), "Player") && !strcmp(bust_cheevos_token(ra), "TOKEN123"), "the user and the token to keep");

	bust_cheevos_load(ra, "00000000000000000000000000000000");
	CHECK(next(BUST_CHEEVOS_EV_NO_GAME, &e), "an unknown disc has no set");
	CHECK(!bust_cheevos_loaded(ra), "nothing loaded for an unknown disc");

	bust_cheevos_load(ra, hash);
	CHECK(next(BUST_CHEEVOS_EV_GAME, &e) && e.id == 4242 && !strcmp(e.title, "Sample") && e.points == 3, "the set loads (%u achievements)", e.points);
	CHECK(bust_cheevos_loaded(ra), "loaded");

	bust_cheevos_poke32(ra, 0x800D1240u, 0);
	for (int i = 0; i < 10; i++) {
		bust_cheevos_frame(ra);
	}
	CHECK(!next(BUST_CHEEVOS_EV_UNLOCK, &e), "nothing unlocks while no condition holds");
	bust_cheevos_achievement list[8];
	int const n = bust_cheevos_achievements(ra, list, 8);
	int unsupported = 0;
	for (int i = 0; i < n && i < 8; i++) {
		unsupported += list[i].unsupported && list[i].id == 102;
		CHECK(!(list[i].unsupported && list[i].id != 102), "achievement %u is supported", list[i].id);
	}
	CHECK(n == 3 && unsupported == 1, "the achievement on an unserved address is switched off (%d of %d)", unsupported, n);

	bust_cheevos_poke8(ra, 0x800D1234u, 5);
	bust_cheevos_frame(ra);
	CHECK(next(BUST_CHEEVOS_EV_UNLOCK, &e) && e.id == 101 && e.points == 10 && !strcmp(e.title, "Served"), "the served achievement unlocks");
	CHECK(casual_unlocks == 1, "the unlock is sent as a casual one (%d)", casual_unlocks);
	bust_cheevos_frame(ra);
	CHECK(!next(BUST_CHEEVOS_EV_UNLOCK, &e), "once only");

	/* no answer from the server: the unlock is announced, kept and sent again */
	offline = true;
	bust_cheevos_poke16(ra, 0x800D1240u, 0x1234);
	bust_cheevos_frame(ra);
	CHECK(next(BUST_CHEEVOS_EV_UNLOCK, &e) && e.id == 103, "an unlock with the server away");
	CHECK(casual_unlocks == 1, "not yet taken by the server");

	CHECK(hardcore_asked == 0, "no request asks for hardcore:\n%s", log_text);
	CHECK(strstr(log_text, "r=startsession") && strstr(log_text, "h=0"), "the session starts in casual mode");
	bust_cheevos_close(ra);

	printf(failures ? "test_cheevos: %d FAILED\n" : "test_cheevos: ok\n", failures);
	return failures != 0;
#endif
}
