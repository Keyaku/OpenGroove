/* test_bt_list.c — the nearby devices' list the Bluetooth backends share (net/bt.h bust_bt_list_heard, _fresh).
 *
 * A device heard again is merged by its id (the name kept unless a new one comes, the ways added, the signal and the time
 * the new ones); the list runs nearer first (an unknown signal last), then by name; a full list takes no newcomer; a device
 * not heard for BUST_BT_GONE_US goes, one whose time lies ahead (kept on purpose) stays.
 */
#include <stdio.h>
#include <string.h>

#include "../src/net/bt.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bust_bt_device dev(char const *const name, char const *const id, int const rssi, bool const le, u64 const at)
{
	bust_bt_device d;
	memset(&d, 0, sizeof(d));
	snprintf(d.name, sizeof(d.name), "%s", name);
	snprintf(d.id, sizeof(d.id), "%s", id);
	d.rssi = (s16)rssi;
	d.le = le;
	d.classic = !le;
	d.seen_us = at;
	return d;
}

int main(void)
{
	bust_bt_device list[4];
	int n = 0;
	bust_bt_device d = dev("FAR", "a", -90, true, 1000);
	n = bust_bt_list_heard(list, n, 4, &d);
	d = dev("NEAR", "b", -40, true, 1000);
	n = bust_bt_list_heard(list, n, 4, &d);
	d = dev("UNKNOWN", "c", 0, false, 1000);
	n = bust_bt_list_heard(list, n, 4, &d);
	CHECK(n == 3 && !strcmp(list[0].name, "NEAR") && !strcmp(list[1].name, "FAR") && !strcmp(list[2].name, "UNKNOWN"), "nearer first, the unknown signal last");
	d = dev("", "a", -30, false, 2000);
	n = bust_bt_list_heard(list, n, 4, &d);
	CHECK(n == 3 && !strcmp(list[0].id, "a") && !strcmp(list[0].name, "FAR") && list[0].le && list[0].classic && list[0].seen_us == 2000,
		"heard again: merged, moved up, its name kept, both ways");
	d = dev("D", "d", -50, true, 2000);
	n = bust_bt_list_heard(list, n, 4, &d);
	d = dev("E", "e", -10, true, 2000);
	n = bust_bt_list_heard(list, n, 4, &d);
	CHECK(n == 4, "a full list takes no newcomer (%d)", n);
	u64 const now = 1000 + (u64)BUST_BT_GONE_US + 1;
	list[1].seen_us = now + 5000000u;   /* kept on purpose */
	n = bust_bt_list_fresh(list, n, now);
	CHECK(n == 3, "the ones not heard for too long go (%d left)", n);
	CHECK(bust_bt_name_cut("PLAYER", 6, 13) == 6 && bust_bt_name_cut("PLAYER", 6, 4) == 4, "a name cut to its room");
	CHECK(bust_bt_name_cut("AB\xc3\x89" "C", 5, 3) == 2 && bust_bt_name_cut("AB\xc3\x89" "C", 5, 4) == 4, "no character cut in two");
	CHECK(bust_bt_name_cut("\xe3\x82\xa2", 3, 2) == 0, "a first character that does not fit leaves none");
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
