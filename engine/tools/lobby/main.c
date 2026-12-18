/* opengroove-lobby — the netplay rendezvous server (src/net/lobby.h, .claude/docs/engine/NETPLAY.md "The internet").
 *
 *   opengroove-lobby [--port N] [--quiet]
 *
 * Pairs players by room code, tells each the other's addresses, and relays the pairs whose routers let no
 * datagram through. One UDP port (37374 by default); no state on disk. A line a minute with the counts. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../src/net/lobby.h"
#include "../../src/net/rendezvous.h"

static volatile sig_atomic_t stop;
static void on_signal(int const s) { (void)s; stop = 1; }

static u64 micros(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (u64)ts.tv_sec * 1000000u + (u64)ts.tv_nsec / 1000u;
}

int main(int const argc, char **const argv)
{
	int port = BUST_RZ_PORT;
	bool quiet = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--port") && i + 1 < argc) {
			port = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--quiet")) {
			quiet = true;
		} else {
			printf("opengroove-lobby [--port N] [--quiet]: the netplay rendezvous server (UDP, %d by default)\n", BUST_RZ_PORT);
			return 1;
		}
	}
	bust_lobby *const l = bust_lobby_open((u16)port);
	if (!l) {
		fprintf(stderr, "opengroove-lobby: cannot bind UDP port %d\n", port);
		return 1;
	}
	bust_lobby_verbose(l, !quiet);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	printf("opengroove-lobby: UDP port %u\n", (unsigned)bust_lobby_port(l));
	fflush(stdout);
	u64 last = micros();
	while (!stop) {
		u64 const now = micros();
		bust_lobby_pump(l, now, 200);
		if (now - last >= 60000000u) {
			last = now;
			int rooms, paired, relayed;
			u64 bytes;
			bust_lobby_counts(l, &rooms, &paired, &relayed, &bytes);
			printf("opengroove-lobby: %d rooms, %d paired, %d relayed, %llu bytes relayed\n", rooms, paired, relayed, (unsigned long long)bytes);
			fflush(stdout);
		}
	}
	bust_lobby_close(l);
	return 0;
}
