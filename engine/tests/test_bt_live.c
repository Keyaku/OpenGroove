/* test_bt_live.c — the machine's own Bluetooth through the backend (net/bt.h), only with BUST_BT_LIVE=1 (it advertises,
 * makes the adapter discoverable for a few seconds and searches; skipped otherwise, and without an adapter that is on).
 *
 * Hosting: the backend offers the game (on Linux the LE channel's PSM, the GATT application and the advertisement BlueZ
 * took, and the classic profile: the log says which) and, with nobody joining, gives no link; it stops. Joining: a search
 * runs for BUST_BT_LIVE_SCAN seconds (6) and lists the devices offering the game nearby (none, unless another device
 * hosts). With BUST_BT_LIVE_HOST=N it hosts for N seconds instead and reports a guest's link (the other device joins).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/net/bt.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static u64 now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (u64)ts.tv_sec * 1000000u + (u64)ts.tv_nsec / 1000u;
}

static void nap(void)
{
	struct timespec const ts = { 0, 100000000 };
	nanosleep(&ts, NULL);
}

int main(void)
{
	char const *const live = getenv("BUST_BT_LIVE");
	if (!live || strcmp(live, "1") != 0) {
		printf("skipped (BUST_BT_LIVE=1 runs it)\nOK\n");
		return 0;
	}
	bust_bt_state const st = bust_bt_state_now();
	printf("backend %s, state %s\n", bust_bt_backend(), st == BUST_BT_READY ? "on" : st == BUST_BT_OFF ? "off" : "absent");
	if (st != BUST_BT_READY) {
		printf("skipped (no adapter that is on)\nOK\n");
		return 0;
	}
	char why[96] = "";
	char const *const host_for = getenv("BUST_BT_LIVE_HOST");
	int const host_s = host_for ? atoi(host_for) : 3;
	CHECK(bust_bt_host_start("PROBE", why, sizeof(why)), "hosting starts (%s)", why);
	bust_link *got = NULL;
	for (u64 until = now_us() + (u64)host_s * 1000000u; now_us() < until && !got; nap()) {
		got = bust_bt_host_accept();
	}
	if (host_for) {
		printf("a guest %s\n", got ? got->what : "did not come");
	} else {
		CHECK(!got, "nobody joined: no link");
	}
	bust_link_free(got);
	bust_bt_host_stop();

	char const *const scan_for = getenv("BUST_BT_LIVE_SCAN");
	int const scan_s = scan_for ? atoi(scan_for) : 6;
	CHECK(bust_bt_scan_start(why, sizeof(why)), "a search starts (%s)", why);
	bust_bt_device near[BUST_BT_DEVICES];
	int n = 0;
	for (u64 until = now_us() + (u64)scan_s * 1000000u; now_us() < until; nap()) {
		n = bust_bt_nearby(near, BUST_BT_DEVICES);
	}
	printf("%d nearby device(s) offering the game\n", n);
	for (int i = 0; i < n; i++) {
		printf("  %s (%s%s%s, %d dBm)\n", near[i].name, near[i].le ? "LE" : "", near[i].le && near[i].classic ? ", " : "", near[i].classic ? "classic" : "",
			near[i].rssi);
	}
	bust_bt_scan_stop();
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
