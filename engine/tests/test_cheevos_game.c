/* test_cheevos_game.c — RetroAchievements through the game itself (.claude/docs/engine/RETROACHIEVEMENTS.md "The memory
 * map"): the game runs scripts/auto/cheevos.lua off screen against a server of the test's on the loopback, logged in by
 * password, with a set of the test's own conditions on PAL's addresses.
 *
 * The script leaves the 1P select with costume B, plays a Story round for a few bars, forces its win from the console
 * and waits for the run's next round. So: the costume flag rising in the ladder's scene unlocks (401), a bar's gate in
 * the round does (402: the round's bytes, a frame a tick), the ladder's step after the forced win does not unlock as a
 * ladder's (404) and does as scene kind 0's (405: the step is served, the run marked), and every unlock is sent as a
 * casual one. A second run, on the login the first kept, runs scripts/auto/cheevos_page.lua: EXTRA's RETROACHIEVEMENTS
 * page lists the set, a press on a row shows the achievement, LOG OUT deletes the kept login. Skipped without a disc tree
 * or an HTTPS client.
 */
#ifdef _WIN32
#include <stdio.h>

int main(void)
{
	printf("test_cheevos_game: not on this system\nOK\n");
	return 0;
}
#else
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/cheevos/cheevos_http.h"
#include "../src/pack/png.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static int listener = -1;
static char awards[2048];       /* every award request's form */
static int hardcore;            /* requests carrying h=1 */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static char const SET_FORM[] = "{\"Success\":true,\"GameId\":4242,\"Title\":\"Sample\",\"ConsoleId\":12,\"ImageIconUrl\":\"http://server/Images/1.png\","
	"\"RichPresenceGameId\":4242,\"RichPresencePatch\":\"\",\"Sets\":[{\"AchievementSetId\":1,\"GameId\":4242,\"Title\":null,"
	"\"Type\":\"core\",\"ImageIconUrl\":\"http://server/Images/1.png\",\"Achievements\":["
	"{\"ID\":401,\"Title\":\"Costume\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH0615b8=1_d0xH068754=0_0xH068754=1\","
	"\"Author\":\"A\",\"BadgeName\":\"00001\",\"BadgeURL\":\"@/Badge/00001.png\",\"Created\":1367266583,\"Modified\":1376929305},"
	"{\"ID\":402,\"Title\":\"Bar\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH0615b8=1_0xH06875c=145.2.\","
	"\"Author\":\"A\",\"BadgeName\":\"00002\",\"BadgeURL\":\"@/Badge/00002.png\",\"Created\":1367266583,\"Modified\":1376929305},"
	"{\"ID\":404,\"Title\":\"Step\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH0615b8=1_d0xH068763=0_0xH068763=1\","
	"\"Author\":\"A\",\"BadgeName\":\"00004\",\"BadgeURL\":\"@/Badge/00004.png\",\"Created\":1367266583,\"Modified\":1376929305},"
	"{\"ID\":405,\"Title\":\"Marked\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH0615b8=0_d0xH068763=0_0xH068763=1\","
	"\"Author\":\"A\",\"BadgeName\":\"00005\",\"BadgeURL\":\"@/Badge/00005.png\",\"Created\":1367266583,\"Modified\":1376929305}"
	"],\"Leaderboards\":[]}]}";

static char SET[4096];          /* SET_FORM with the server's own address at each @ */
static u8 *badge;               /* a 64 x 64 picture, the same for each */
static size_t badge_size;
static int badges_asked;

static void set_make(unsigned const port)
{
	size_t n = 0;
	for (char const *p = SET_FORM; *p && n + 64 < sizeof SET; p++) {
		if (*p == '@') {
			n += (size_t)snprintf(SET + n, sizeof SET - n, "http://127.0.0.1:%u", port);
		} else {
			SET[n++] = *p;
		}
	}
	static u8 pixels[64 * 64 * 3];
	for (size_t i = 0; i < sizeof pixels; i++) {
		pixels[i] = (u8)(i % 3 == 0 ? 255 : 0);
	}
	badge = bust_png_encode(pixels, 64, 64, 3, &badge_size);
}

/* One request read whole (its headers, then the body its Content-Length gives) and answered by its `r=` action. */
static void answer(int const s)
{
	static char req[16384];
	size_t n = 0, want = 0;
	char const *body = NULL;
	while (n + 1 < sizeof(req)) {
		ssize_t const got = recv(s, req + n, sizeof(req) - 1 - n, 0);
		if (got <= 0) {
			break;
		}
		n += (size_t)got;
		req[n] = 0;
		if (!body && (body = strstr(req, "\r\n\r\n")) != NULL) {
			body += 4;
			char const *const cl = strstr(req, "Content-Length:");
			want = cl ? (size_t)strtoul(cl + 15, NULL, 10) : 0;
		}
		if (body && n - (size_t)(body - req) >= want) {
			break;
		}
	}
	char const *const q = body && *body ? body : req;   /* a POST's form, else the GET's line */
	char const *out = "{\"Success\":true}";
	char award[160];
	pthread_mutex_lock(&lock);
	hardcore += strstr(q, "h=1") != NULL;
	if (strstr(q, "r=login2")) {
		out = "{\"Success\":true,\"User\":\"Player\",\"AvatarUrl\":\"http://server/UserPic/Player.png\",\"Token\":\"TOKEN123\",\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}";
	} else if (strstr(q, "r=achievementsets")) {
		out = SET;
	} else if (strstr(q, "r=awardachievement")) {
		char const *const a = strstr(q, "a=");
		snprintf(awards + strlen(awards), sizeof(awards) - strlen(awards), "%.200s\n", q);
		snprintf(award, sizeof(award), "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":1,\"AchievementID\":%lu,\"AchievementsRemaining\":1}", a ? strtoul(a + 2, NULL, 10) : 0ul);
		out = award;
	}
	bool const picture = !strncmp(req, "GET /Badge/", 11);
	badges_asked += picture;
	pthread_mutex_unlock(&lock);
	void const *const sent = picture ? (void const *)badge : out;
	size_t const size = picture ? badge_size : strlen(out);
	char head[160];
	int const len = snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", picture ? "image/png" : "application/json", size);
	(void)!send(s, head, (size_t)len, 0);
	(void)!send(s, sent, size, 0);
}

static void *serve(void *arg)
{
	(void)arg;
	for (;;) {
		int const s = accept(listener, NULL, NULL);
		if (s < 0) {
			return NULL;   /* the listener is closed: the test is over */
		}
		answer(s);
		close(s);
	}
}

/* A run of the game off screen against the test's server, the settings and the kept login in `dir`; its output read into
 * `out`, its own account (the `ra:` and the script's lines) passed on. The game's status. */
static int run_game(char const *const dir, unsigned const port, char const *const disc, char const *const args, char *const out, size_t const size)
{
	char cmd[4096], path[1200];
	snprintf(cmd, sizeof cmd, "SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy BUST_STRICT_DATA=1 BUST_RA_HOST=http://127.0.0.1:%u BUST_RA_PASSWORD=secret "
		"timeout 240 ./build/bust_a_groove --disc '%s' --settings '%s/settings.txt' %s > '%s/out.txt' 2>&1", port, disc, dir, args, dir);
	int const rc = system(cmd);
	snprintf(path, sizeof path, "%s/out.txt", dir);
	FILE *const f = fopen(path, "r");
	size_t const n = f ? fread(out, 1, size - 1, f) : 0;
	if (f) {
		fclose(f);
	}
	out[n] = 0;
	for (char const *l = out; l && *l;) {
		char const *const e = strchr(l, '\n');
		if (!strncmp(l, "ra:", 3) || !strncmp(l, "auto:", 5) || !strncmp(l, "FAIL", 4)) {
			printf("  %.*s\n", e ? (int)(e - l) : (int)strlen(l), l);
		}
		l = e ? e + 1 : NULL;
	}
	return rc;
}

#ifdef BUST_CHEEVOS
/* The notice's badge in a shot of the page: the test's picture is one red, which one not yet earned shows as the grey
 * 38 (a console line is 1.5 units wide). */
static void check_badge_drawn(char const *const path)
{
	static u8 data[8 << 20];
	FILE *const f = fopen(path, "rb");
	size_t const n = f ? fread(data, 1, sizeof data, f) : 0;
	if (f) {
		fclose(f);
	}
	bust_image im;
	if (!n || !bust_png_decode(data, n, &im)) {
		CHECK(false, "a shot of the notice (%zu bytes)", n);
		return;
	}
	/* three of the notice's 12-line pitches tall, 54 units of the 683 wide: the lines with a run of that length */
	int const across = (int)(im.width * 54 / 683);
	int lines = 0;
	for (u32 y = 0; y < im.height; y++) {
		int run = 0;
		bool found = false;
		for (u32 x = 0; x <= im.width; x++) {
			u8 const *const p = im.pixels + ((size_t)y * im.width + x) * (size_t)im.channels;
			if (x < im.width && p[0] >= 33 && p[0] <= 41 && p[0] == p[1] && p[1] == p[2]) {
				run++;
			} else {
				found |= run >= across - 1 && run <= across + 1;
				run = 0;
			}
		}
		lines += found;
	}
	int const tall = (int)(im.height * 36 / 256);
	CHECK(lines >= tall - 1 && lines <= tall + 1, "the notice shows the badge (%d lines of %d across in %u x %u)", lines, across, im.width, im.height);
	bust_free(im.pixels);
}
#endif

int main(int const argc, char **const argv)
{
#if !defined(BUST_CHEEVOS)
	(void)argc; (void)argv;
	printf("test_cheevos_game: built without RetroAchievements: skipped\nOK\n");
	return 0;
#else
	char exe[1200];
	struct stat st;
	snprintf(exe, sizeof exe, "%s/SCES_013.13", argc > 1 ? argv[1] : "");
	if (argc < 2 || stat(exe, &st) != 0) {
		printf("test_cheevos_game: no PAL disc tree given: skipped\nOK\n");
		return 0;
	}
	bust_cheevos_http *const h = bust_cheevos_http_open();
	if (!h) {
		printf("test_cheevos_game: no HTTPS client on this machine: skipped\nOK\n");
		return 0;
	}
	bust_cheevos_http_close(h);
	listener = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t len = sizeof(addr);
	CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&addr, sizeof(addr)) == 0 && listen(listener, 8) == 0
		&& getsockname(listener, (struct sockaddr *)&addr, &len) == 0, "a listener on the loopback");
	set_make((unsigned)ntohs(addr.sin_port));
	pthread_t thread;
	pthread_create(&thread, NULL, serve, NULL);

	char const *const cfg = getenv("XDG_CONFIG_HOME");
	char dir[1024], path[1200];
	snprintf(dir, sizeof dir, "%s/cheevos_game", cfg && *cfg ? cfg : "/tmp");
	mkdir(dir, 0700);
	snprintf(path, sizeof path, "%s/settings.txt", dir);
	FILE *f = fopen(path, "w");
	if (f) {
		fprintf(f, "show_logos 0\nshow_intro 0\n");   /* the boot's logos and opening movie hold the game most of a minute */
		fclose(f);
	}
	unsigned const port = (unsigned)ntohs(addr.sin_port);
	static char out[1 << 20];
	int rc = run_game(dir, port, argv[1], "--auto scripts/auto/cheevos.lua", out, sizeof(out));
	CHECK(rc == 0, "the game's run ends well (status %d)", rc);
	CHECK(strstr(out, "ra: 4 of 4 badges fetched") != NULL && badges_asked == 4, "the set's badges are fetched once each (%d asked for)", badges_asked);
	CHECK(strstr(out, "cheevos: the run went on") != NULL, "the script reached its end");
	CHECK(strstr(out, "ra: unlocked 401 ") != NULL, "costume B in the ladder's scene unlocks");
	CHECK(strstr(out, "ra: unlocked 402 ") != NULL, "a bar's gate in the round unlocks");
	CHECK(strstr(out, "ra: unlocked 404 ") == NULL, "the step after a forced win does not unlock as the ladder's");
	CHECK(strstr(out, "ra: unlocked 405 ") != NULL, "the step is served under scene kind 0");
	CHECK(strstr(awards, "a=401") && strstr(awards, "a=402") && strstr(awards, "a=405") && !strstr(awards, "a=404"), "the server got those unlocks");
	CHECK(strstr(out, "notice: RETROACHIEVEMENTS / THIS RUN EARNS NO ACHIEVEMENTS / THE CONSOLE ENDED THE ROUND") != NULL, "the player is told the run earns nothing, and why");
	CHECK(strstr(awards, "h=0") && hardcore == 0, "as casual ones (%d requests asked for hardcore)", hardcore);
	snprintf(path, sizeof path, "%s/cheevos.txt", dir);
	CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600, "the login is kept beside the settings, the user's alone");

	/* the page, on the kept login */
	char shot[1200];
	snprintf(shot, sizeof shot, "%s/badge.png", dir);
	setenv("BUST_RA_SHOT", shot, 1);
	rc = run_game(dir, port, argv[1], "--auto scripts/auto/cheevos_page.lua", out, sizeof(out));
	check_badge_drawn(shot);
	shutdown(listener, SHUT_RDWR);
	close(listener);
	pthread_join(thread, NULL);
	CHECK(rc == 0, "the page's run ends well (status %d)", rc);
	CHECK(badges_asked == 4, "the second run finds the badges kept (%d asked for in all)", badges_asked);
	CHECK(strstr(out, "cheevos: logged out") != NULL, "its script reached its end");
	CHECK(strstr(out, "notice: NOT EARNED YET / ") != NULL, "a press on an achievement's row shows it");
	CHECK(strstr(out, "ra: logged out") != NULL && stat(path, &st) != 0, "LOG OUT deletes the kept login");

	printf(failures ? "FAILURES\n" : "OK\n");
	return failures != 0;
#endif
}
#endif
