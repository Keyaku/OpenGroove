/* test_net_recent.c — the players met over the network (app/net_recent.h).
 *
 * Met players go first, the one met again moves to the front with its tally and address kept (an address only replaced
 * when one is given), a ninth pushes out the oldest; the results count; the file written and read back gives the same
 * list (a name with spaces, a player with no address); a file that is not one reads as empty.
 */
#include <stdio.h>
#include <string.h>

#include <unistd.h>

#include "../src/app/net_recent.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bool same(bust_net_recent const *const a, bust_net_recent const *const b)
{
	return !memcmp(a->key, b->key, 32) && !strcmp(a->name, b->name) && !strcmp(a->address, b->address) && a->wins == b->wins
		&& a->losses == b->losses && a->draws == b->draws && a->when == b->when;
}

static void key_of(int const n, u8 key[32])
{
	for (int i = 0; i < 32; i++) {
		key[i] = (u8)(n * 31 + i);
	}
}

int main(void)
{
	static bust_net_recents r;
	memset(&r, 0, sizeof(r));
	u8 k[10][32];
	for (int i = 0; i < 10; i++) {
		key_of(i + 1, k[i]);
	}
	bust_net_recent_meet(&r, k[0], "RIVAL A B", "192.0.2.10:37373", 100);
	bust_net_recent_meet(&r, k[1], "RIVAL B", NULL, 200);
	CHECK(r.count == 2 && !strcmp(r.e[0].name, "RIVAL B") && !strcmp(r.e[1].name, "RIVAL A B"), "the newest first");
	bust_net_recent_result(&r, k[0], 1);
	bust_net_recent_result(&r, k[0], 1);
	bust_net_recent_result(&r, k[0], -1);
	bust_net_recent_result(&r, k[0], 0);
	bust_net_recent_meet(&r, k[0], "RIVAL A", NULL, 300);
	bust_net_recent const *const a = &r.e[0];
	CHECK(r.count == 2 && !memcmp(a->key, k[0], 32) && !strcmp(a->name, "RIVAL A") && !strcmp(a->address, "192.0.2.10:37373")
		&& a->wins == 2 && a->losses == 1 && a->draws == 1 && a->when == 300, "met again: to the front, the name new, the address and tally kept");
	bust_net_recent_meet(&r, k[0], "RIVAL A", "198.51.100.7:40000", 400);
	CHECK(!strcmp(r.e[0].address, "198.51.100.7:40000"), "a new address replaces the old");
	for (int i = 2; i < 10; i++) {
		char name[16];
		snprintf(name, sizeof(name), "P%d", i);
		bust_net_recent_meet(&r, k[i], name, NULL, (u64)(500 + i));
	}
	CHECK(r.count == BUST_NET_RECENT && !strcmp(r.e[0].name, "P9") && !bust_net_recent_find(&r, k[1]) && !bust_net_recent_find(&r, k[0]),
		"eight kept: the two oldest gone");

	char path[] = "/tmp/test_net_recent.XXXXXX";
	int const fd = mkstemp(path);
	if (fd >= 0) {
		close(fd);
	}
	memset(&r, 0, sizeof(r));
	bust_net_recent_meet(&r, k[0], "RIVAL A B", "192.0.2.10:37373", 100);
	bust_net_recent_meet(&r, k[1], "RIVAL B", NULL, 200);
	bust_net_recent_result(&r, k[0], 1);
	bust_net_recent_result(&r, k[1], -1);
	CHECK(bust_net_recent_save(&r, path), "written");
	static bust_net_recents back;
	bust_net_recent_load(&back, path);
	CHECK(back.count == 2 && same(&back.e[0], &r.e[0]) && same(&back.e[1], &r.e[1]),
		"read back the same (%d)", back.count);
	FILE *const f = fopen(path, "w");
	if (f) {
		fputs("not a list\n", f);
		fclose(f);
	}
	bust_net_recent_load(&back, path);
	CHECK(back.count == 0, "a file that is not one: empty");
	unlink(path);
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
