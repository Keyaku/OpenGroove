/* test_cheevos_http.c — the HTTPS back end of RetroAchievements' client (src/cheevos/cheevos_http.h) against a server on the loopback.
 *
 * A login by password goes out as a POST with the client's User-Agent and form type, the server's answer comes back
 * through the pump and logs the client in; a server that is not there is answered as no connection, which the client
 * reports as a failed login. The achievements' pictures (src/app/cheevos_badge.h) come the same way: fetched once, kept,
 * read back with and without their colours; an answer that is no picture, a missing one and an address that is not
 * https (the test's own server apart) keep nothing. Without an HTTPS client on the machine (no libcurl) there is nothing to test.
 */
#ifdef _WIN32
#include <stdio.h>

int main(void)
{
	printf("test_cheevos_http: its server uses POSIX sockets: not run on Windows\ntest_cheevos_http: ok\n");
	return 0;
}
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../src/app/cheevos_badge.h"
#include "../src/app/paths.h"
#include "../src/cheevos/cheevos_http.h"
#include "../src/pack/png.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static int listener;
static char seen[4096];

/* One request read whole (its headers, then the body its Content-Length gives), one answer. */
static void *serve(void *arg)
{
	(void)arg;
	int const s = accept(listener, NULL, NULL);
	if (s < 0) {
		return NULL;
	}
	size_t n = 0;
	for (;;) {
		ssize_t const got = recv(s, seen + n, sizeof(seen) - 1 - n, 0);
		if (got <= 0) {
			break;
		}
		n += (size_t)got;
		seen[n] = 0;
		char const *const end = strstr(seen, "\r\n\r\n");
		char const *const length = strstr(seen, "Content-Length: ");
		if (end && (!length || strlen(end + 4) >= (size_t)atoi(length + 16))) {
			break;
		}
	}
	static char const body[] = "{\"Success\":true,\"User\":\"Player\",\"AvatarUrl\":\"http://server/UserPic/Player.png\","
		"\"Token\":\"TOKEN123\",\"Score\":0,\"SoftcoreScore\":10,\"Messages\":0}";
	char answer[512];
	int const len = snprintf(answer, sizeof(answer), "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
		"Connection: close\r\n\r\n%s", sizeof(body) - 1, body);
	(void)!send(s, answer, (size_t)len, 0);
	close(s);
	return NULL;
}

/* Pumps until an event of the kind comes or the time runs out. */
static bool wait_event(bust_cheevos_http *const h, bust_cheevos *const ra, bust_cheevos_event_kind const kind, bust_cheevos_event *const e, int const seconds)
{
	for (int i = 0; i < seconds * 100; i++) {
		bust_cheevos_http_pump(h, ra);
		while (bust_cheevos_next_event(ra, e)) {
			if (e->kind == kind) {
				return true;
			}
		}
		struct timespec const nap = { 0, 10 * 1000 * 1000 };
		nanosleep(&nap, NULL);
	}
	return false;
}

#ifdef BUST_CHEEVOS
static int asked;                 /* the pictures' requests so far */
static u8 *picture_png;
static size_t picture_size;

/* The pictures' server: /good.png a picture, /text.png a page, anything else missing. */
static void *serve_pictures(void *arg)
{
	(void)arg;
	for (;;) {
		int const s = accept(listener, NULL, NULL);
		if (s < 0) {
			return NULL;
		}
		char req[2048];
		size_t n = 0;
		while (n + 1 < sizeof(req)) {
			ssize_t const got = recv(s, req + n, sizeof(req) - 1 - n, 0);
			if (got <= 0) {
				break;
			}
			n += (size_t)got;
			req[n] = 0;
			if (strstr(req, "\r\n\r\n")) {
				break;
			}
		}
		asked++;
		bool const good = !strncmp(req, "GET /good.png ", 14), text = !strncmp(req, "GET /text.png ", 14);
		size_t const size = good ? picture_size : 4;
		char head[160];
		int const len = snprintf(head, sizeof(head), "HTTP/1.1 %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", good || text ? "200 OK" : "404 Not Found", size);
		(void)!send(s, head, (size_t)len, 0);
		(void)!send(s, good ? (void const *)picture_png : "text", size, 0);
		close(s);
	}
}

static void test_badges(bust_cheevos_http *const h, bust_cheevos *const ra)
{
	char cache[] = "/tmp/test_cheevos_XXXXXX";
	if (!mkdtemp(cache)) {
		CHECK(false, "a scratch directory");
		return;
	}
	setenv("XDG_CACHE_HOME", cache, 1);   /* before the first look: bust_cache_dir keeps its answer */
	static u8 const pixels[4 * 2 * 3] = { 255, 0, 0, 0, 255, 0, 0, 0, 255, 10, 20, 30, 1, 2, 3, 4, 5, 6, 7, 8, 9, 200, 200, 200 };
	picture_png = bust_png_encode(pixels, 4, 2, 3, &picture_size);
	listener = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t len = sizeof(addr);
	CHECK(picture_png && listener >= 0 && bind(listener, (struct sockaddr *)&addr, sizeof(addr)) == 0 && listen(listener, 4) == 0
		&& getsockname(listener, (struct sockaddr *)&addr, &len) == 0, "a listener for the pictures");
	pthread_t thread;
	pthread_create(&thread, NULL, serve_pictures, NULL);
	char host[64], url[3][96];
	snprintf(host, sizeof(host), "http://127.0.0.1:%u", (unsigned)ntohs(addr.sin_port));
	char const *const file[3] = { "good", "text", "gone" };
	for (int i = 0; i < 3; i++) {
		snprintf(url[i], sizeof(url[i]), "%s/%s.png", host, file[i]);
	}

	for (int run = 0; run < 2; run++) {   /* the second finds the first's picture kept */
		asked = 0;
		bust_cheevos_badges *const b = bust_cheevos_badges_open(h, "test", host);
		for (int i = 0; i < 3; i++) {
			bust_cheevos_badges_want(b, file[i], url[i]);
			bust_cheevos_badges_want(b, file[i], url[i]);
		}
		bust_cheevos_badges_want(b, "../good", url[0]);
		bust_cheevos_badges_want(b, "plain", "http://example.invalid/plain.png");
		bust_cheevos_badges_want(b, "local", "file:///etc/hostname");
		char other[96];   /* in clear from another host than the test's: one that would reach the listener */
		snprintf(other, sizeof(other), "http://localhost:%u/good.png", (unsigned)ntohs(addr.sin_port));
		bust_cheevos_badges_want(b, "clear", other);
		int const due = run ? 2 : 3;
		for (int i = 0; i < 2000 && asked < due; i++) {
			bust_cheevos_badges_pass(b);
			bust_cheevos_http_pump(h, ra);
			struct timespec const nap = { 0, 5 * 1000 * 1000 };
			nanosleep(&nap, NULL);
		}
		for (int i = 0; i < 40; i++) {   /* the last answers, and any request that should not be */
			bust_cheevos_badges_pass(b);
			bust_cheevos_http_pump(h, ra);
			struct timespec const nap = { 0, 5 * 1000 * 1000 };
			nanosleep(&nap, NULL);
		}
		CHECK(asked == due, "run %d: each picture asked for once, a kept one and a refused address never (%d requests, %d due)", run, asked, due);
		bust_cheevos_badges_close(b);
		int w = 0, ht = 0;
		u8 *const rgba = bust_cheevos_badge_read("good", false, &w, &ht);
		CHECK(rgba && w == 4 && ht == 2 && rgba[0] == 255 && rgba[1] == 0 && rgba[3] == 255 && rgba[12] == 10 && rgba[13] == 20 && rgba[14] == 30,
			"the picture as it was sent (%d x %d)", w, ht);
		bust_free(rgba);
		u8 *const grey = bust_cheevos_badge_read("good", true, &w, &ht);
		CHECK(grey && grey[28] == 100 && grey[29] == 100 && grey[30] == 100 && grey[0] == grey[1] && grey[1] == grey[2] && grey[3] == 255,
			"without its colours, half as bright");
		bust_free(grey);
		CHECK(!bust_cheevos_badge_read("text", false, &w, &ht) && !bust_cheevos_badge_read("gone", false, &w, &ht)
			&& !bust_cheevos_badge_read("../badges/good", false, &w, &ht), "what is no picture, missing or no name gives none");
	}
	shutdown(listener, SHUT_RDWR);
	close(listener);
	pthread_join(thread, NULL);
	bust_free(picture_png);
	char path[1200];
	snprintf(path, sizeof(path), "%sbadges/good.png", bust_cache_dir());
	CHECK(remove(path) == 0, "the picture is kept in the cache directory");
	for (int i = 0; i < 2; i++) {   /* its directories, now empty */
		*strrchr(path, '/') = 0;
		rmdir(path);
	}
	rmdir(cache);
}
#endif

int main(void)
{
#if !defined(BUST_CHEEVOS)
	printf("test_cheevos_http: built without RetroAchievements: skipped\nOK\n");
	return 0;
#else
	bust_cheevos_http *const h = bust_cheevos_http_open();
	if (!h) {
		printf("test_cheevos_http: no HTTPS client on this machine, nothing to test\ntest_cheevos_http: ok\n");
		return 0;
	}
	listener = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t len = sizeof(addr);
	CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&addr, sizeof(addr)) == 0 && listen(listener, 1) == 0
		&& getsockname(listener, (struct sockaddr *)&addr, &len) == 0, "a listener on the loopback");
	pthread_t thread;
	pthread_create(&thread, NULL, serve, NULL);

	bust_cheevos *const ra = bust_cheevos_open("v0.6.0", "Linux", bust_cheevos_http_send, h);
	char host[64];
	snprintf(host, sizeof(host), "http://127.0.0.1:%u", (unsigned)ntohs(addr.sin_port));
	bust_cheevos_set_host(ra, host);

	bust_cheevos_event e;
	bust_cheevos_login_password(ra, "Player", "se cret&1");
	CHECK(wait_event(h, ra, BUST_CHEEVOS_EV_LOGIN, &e, 20) && !strcmp(e.title, "Player"), "the login's answer comes back through the pump");
	pthread_join(thread, NULL);
	CHECK(!strncmp(seen, "POST /dorequest.php HTTP/1.1\r\n", 30), "a POST to the server's one page: %.40s", seen);
	CHECK(strstr(seen, "\r\nUser-Agent: OpenGroove/0.6.0 (Linux) rcheevos/"), "the client's User-Agent");
	CHECK(strstr(seen, "\r\nContent-Type: application/x-www-form-urlencoded"), "the form's type");
	CHECK(strstr(seen, "r=login2&u=Player&p=se+cret%261") || strstr(seen, "r=login2&u=Player&p=se%20cret%261"), "the form's body, escaped");
	CHECK(!strcmp(bust_cheevos_token(ra), "TOKEN123"), "logged in with the server's token");

	/* the listener is gone: no answer */
	close(listener);
	bust_cheevos_logout(ra);
	bust_cheevos_login_token(ra, "Player", "TOKEN123");
	CHECK(wait_event(h, ra, BUST_CHEEVOS_EV_LOGIN_FAILED, &e, 40), "no server: the login fails");
	CHECK(!bust_cheevos_logged_in(ra), "not logged in without a server");

	test_badges(h, ra);

	bust_cheevos_close(ra);
	bust_cheevos_http_close(h);
	printf(failures ? "test_cheevos_http: %d FAILED\n" : "test_cheevos_http: ok\n", failures);
	return failures != 0;
#endif
}
#endif
