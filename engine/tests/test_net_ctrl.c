/* test_net_ctrl.c — a phone as a controller at the session's level (net/session.h bust_session_set_controller).
 *
 * A controller joins a host waiting for one even with another disc edition and other content, and its buttons (CTRL)
 * reach the host as they change; a player at a host waiting for a controller, and a controller at a host waiting for a
 * player, are refused with the role's reason, both ends closed.
 */
#include <stdio.h>
#include <string.h>

#include "../src/net/link.h"
#include "../src/net/session.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bust_session s[2];
static u64 t = 1000000;

static void pump(int const steps)
{
	for (int i = 0; i < steps; i++) {
		t += 5000;
		bust_session_pump(&s[0], t);
		bust_session_pump(&s[1], t);
	}
}

static bust_msg_hello hello(char const *const name, u32 const nonce, u8 const edition, u32 const content)
{
	bust_msg_hello h;
	memset(&h, 0, sizeof(h));
	h.nonce = nonce;
	h.edition = edition;
	h.content = content;
	snprintf(h.name, sizeof(h.name), "%s", name);
	return h;
}

/* A host and a guest, each a controller's or not. */
static void pair(bool const host_ctrl, bool const guest_ctrl, u8 const guest_edition)
{
	bust_link *a, *b;
	bust_link_mem_pair(&a, &b, 2000);
	bust_msg_hello const h0 = hello("TV", 1, 0, 7), h1 = hello("PHONE", 2, guest_edition, guest_ctrl ? 99 : 7);
	bust_session_begin(&s[0], a, 0, &h0, NULL);
	bust_session_begin(&s[1], b, 1, &h1, NULL);
	if (host_ctrl) {
		bust_session_set_controller(&s[0]);
	}
	if (guest_ctrl) {
		bust_session_set_controller(&s[1]);
	}
	pump(100);
}

int main(void)
{
	pair(true, true, 2);
	CHECK(bust_session_open(&s[0]) && bust_session_open(&s[1]), "a controller joins whatever its disc (%s / %s)", s[0].why_text, s[1].why_text);
	bust_session_ctrl_out(&s[1], 0x0100);
	pump(10);
	CHECK(s[0].ctrl_held == 0x0100 && s[0].ctrl_at, "its buttons reach the host");
	bust_session_ctrl_out(&s[1], 0);
	pump(10);
	CHECK(s[0].ctrl_held == 0, "and their release");
	bust_session_ctrl_out(&s[0], 0x0040);   /* the host sends none */
	pump(10);
	CHECK(s[1].ctrl_held == 0, "the host has no buttons to send");
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);

	pair(true, false, 0);
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[1].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_ROLE,
		"a player at a host waiting for a controller: refused (%s / %s)", s[0].why_text, s[1].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);

	pair(false, true, 0);
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[1].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_ROLE,
		"a controller at a host waiting for a player: refused (%s / %s)", s[0].why_text, s[1].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
