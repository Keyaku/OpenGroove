/* test_netplay_app.c — the NETWORK screen's controller (app/netplay.h) without a window.
 *
 * The select's lockstep: two controllers on an in-memory link with a delay, each fed its own presses every game frame
 * (one side's frames slower), run the same ticks with the same two inputs in the same order, and a press made while a side
 * waits is carried, never lost or doubled. The screen: the cursor walks the selectable rows only (headings and lines
 * skipped), LOCAL NETWORK > HOST A GAME waits on a port and shows it, CANCEL and BACK come back, BACK from the ways closes
 * the screen; an address is typed and one that does not read says so (no resolver asked).
 */
#include <stdlib.h>
#include <string.h>

#include "../src/app/netplay.h"
#include "../src/game/matcher.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bust_netplay np[2];

static void hello(bust_netplay *const n, char const *const name, u32 const nonce)
{
	memset(&n->hello, 0, sizeof(n->hello));
	n->hello.edition = 0;
	n->hello.content = 0;
	n->hello.nonce = nonce;
	n->hello.records[0] = nonce == 1;   /* the host has cleared a run */
	n->hello.records[2] = nonce == 2;   /* the guest has an unlock */
	snprintf(n->hello.name, sizeof(n->hello.name), "%s", name);
	snprintf(n->hello.version, sizeof(n->hello.version), "test");
}

/* A tick each side ran: the inputs it saw. */
typedef struct {
	u16 pressed[2], held[2];
	u8 point[2];
} tick_in;

static void test_lockstep(void)
{
	memset(np, 0, sizeof(np));
	bust_link *a, *b;
	bust_link_mem_pair(&a, &b, 45000);   /* 45 ms each way: a little more than the select's 4-tick delay */
	hello(&np[0], "HOST", 1);
	hello(&np[1], "GUEST", 2);
	bust_session_begin(&np[0].session, a, 0, &np[0].hello, NULL);
	bust_session_begin(&np[1].session, b, 1, &np[1].hello, NULL);
	np[0].session_on = np[1].session_on = true;
	u64 t = 1000000;
	for (int i = 0; i < 100 && !(bust_netplay_live(&np[0]) && bust_netplay_live(&np[1])); i++) {
		bust_netplay_pump(&np[0], t += 5000);
		bust_netplay_pump(&np[1], t);
	}
	CHECK(bust_netplay_live(&np[0]) && bust_netplay_live(&np[1]), "both past the handshake");
	bust_records mine;
	bust_records_init(&mine);
	mine.clear_a = 1;
	bust_netplay_select_begin(&np[0], &mine);
	bust_records_init(&mine);
	mine.unlock5 = 1;   /* as the guest's handshake said */
	bust_netplay_select_begin(&np[1], &mine);
	CHECK(np[0].records.clear_a == 1 && np[0].records.unlock5 == 1 && np[1].records.clear_a == 1 && np[1].records.unlock5 == 1,
		"the lock's flags merged on both sides");

	enum { TICKS = 600 };
	static tick_in seen[2][TICKS];
	int ran[2] = { 0, 0 };
	u32 sent_presses[2] = { 0, 0 }, frames[2] = { 0, 0 };
	for (int step = 0; step < 4000 && (ran[0] < TICKS || ran[1] < TICKS); step++) {
		t += 20000;
		for (int s = 0; s < 2; s++) {
			bust_netplay_pump(&np[s], t);
			/* the guest's frames come a fifth slower (another clock), each side presses on its own rhythm */
			int const due = s == 0 ? 1 : (step % 5 != 4);
			for (int k = 0; k < due; k++) {
				u16 const press = (frames[s] % (s ? 7 : 11)) == 3 ? (u16)(s ? BUST_PAD_RIGHT : BUST_PAD_CROSS) : 0;
				sent_presses[s] += press != 0;
				u8 const point = (frames[s] % 13) == 6 ? (u8)(1 + frames[s] % 9) : 0;
				bust_netplay_select_local(&np[s], press, (u16)(frames[s] & 0x0f), point, 0);
				frames[s]++;
			}
			bust_session_fe in[2];
			while (ran[s] < TICKS && bust_netplay_select_next(&np[s], in)) {
				seen[s][ran[s]] = (tick_in){ { in[0].pressed, in[1].pressed }, { in[0].held, in[1].held }, { in[0].point, in[1].point } };
				ran[s]++;
			}
		}
	}
	CHECK(ran[0] == TICKS && ran[1] == TICKS, "both ran %d ticks (%d, %d)", TICKS, ran[0], ran[1]);
	bool same = true;
	u32 got[2] = { 0, 0 };
	for (int i = 0; i < TICKS; i++) {
		same = same && !memcmp(&seen[0][i], &seen[1][i], sizeof(tick_in));
		got[0] += seen[0][i].pressed[0] != 0;
		got[1] += seen[0][i].pressed[1] != 0;
	}
	CHECK(same, "both sides saw the same inputs on every tick");
	CHECK(seen[0][0].pressed[0] == 0 && seen[0][3].pressed[1] == 0, "the delay's first ticks are empty");
	/* the presses reach the ticks (a press made while its side waited rides on its next tick, merged with another press of the
	 * same ticks at most): none doubled, few merged, the last ones after the ticks counted */
	CHECK(got[0] > 0 && got[1] > 0 && got[0] <= sent_presses[0] && got[1] <= sent_presses[1] && got[0] * 10 >= sent_presses[0] * 8
		&& got[1] * 10 >= sent_presses[1] * 8, "presses kept: host %u of %u, guest %u of %u", got[0], sent_presses[0], got[1], sent_presses[1]);
	bust_netplay_close(&np[0]);
	bust_netplay_close(&np[1]);
}

/* The screen's rows as text, and the cursor's. */
static char const *cursor_row(bust_netplay const *const n)
{
	static char rows[BUST_NP_ROWS][64];
	char title[64];
	int cursor = 0;
	int const count = bust_netplay_rows(n, rows, BUST_NP_ROWS, &cursor, title, sizeof(title));
	return cursor >= 0 && cursor < count ? rows[cursor] : "";
}

static bool has_row(bust_netplay const *const n, char const *const what)
{
	char rows[BUST_NP_ROWS][64], title[64];
	int cursor = 0;
	int const count = bust_netplay_rows(n, rows, BUST_NP_ROWS, &cursor, title, sizeof(title));
	for (int i = 0; i < count; i++) {
		if (strstr(rows[i], what)) {
			return true;
		}
	}
	return false;
}

/* The index of the first row holding `what`, -1 none. */
static int row_index(bust_netplay const *const n, char const *const what)
{
	char rows[BUST_NP_ROWS][64], title[64];
	int cursor = 0;
	int const count = bust_netplay_rows(n, rows, BUST_NP_ROWS, &cursor, title, sizeof(title));
	for (int i = 0; i < count; i++) {
		if (strstr(rows[i], what)) {
			return i;
		}
	}
	return -1;
}

static void test_screen(void)
{
	bust_netplay *const n = &np[0];
	memset(n, 0, sizeof(*n));
	hello(n, "HOST", 1);
	bust_netplay_open(n);
	n->bt_state = BUST_BT_ABSENT;   /* the test's machine's Bluetooth left out */
	n->bt_state_at = ~0ull >> 1;
	n->server[0] = 0;
	n->cursor = 0;   /* on the BLUETOOTH heading: Down goes to the first row the cursor may take */
	bust_netplay_input(n, BUST_PAD_DOWN);
	CHECK(n->open && n->screen == BUST_NP_MENU, "the ways");
	CHECK(!strcmp(cursor_row(n), "HOST A GAME"), "the cursor on LOCAL NETWORK's first row, past the headings and Bluetooth's line (%s)",
		cursor_row(n));
	CHECK(has_row(n, "NO BLUETOOTH") && has_row(n, "NO SERVER SET FOR ROOMS"), "the missing ways say so");
	bust_netplay_input(n, BUST_PAD_UP);
	CHECK(!strcmp(cursor_row(n), "BE A CONTROLLER"), "up from the first wraps to the last (%s)", cursor_row(n));
	CHECK(has_row(n, "PHONE AS CONTROLLER") && has_row(n, "LET A PHONE JOIN"), "the controller's rows");
	bust_netplay_input(n, BUST_PAD_DOWN);
	CHECK(!strcmp(cursor_row(n), "HOST A GAME"), "and down wraps back (%s)", cursor_row(n));
	/* a tap: the cursor on the row tapped, so the confirm that follows is that row's */
	int const join = row_index(n, "JOIN A GAME"), host = row_index(n, "HOST A GAME");
	CHECK(join > host && bust_netplay_point(n, join) && !strcmp(cursor_row(n), "JOIN A GAME"), "a tap on JOIN A GAME takes the cursor (%s)",
		cursor_row(n));
	CHECK(!bust_netplay_point(n, 0) && !strcmp(cursor_row(n), "JOIN A GAME"), "a tap on a heading takes nothing");
	CHECK(!bust_netplay_point(n, row_index(n, "NO BLUETOOTH")) && !bust_netplay_point(n, 999), "nor a line, nor past the rows");
	CHECK(bust_netplay_point(n, host) && !strcmp(cursor_row(n), "HOST A GAME"), "a tap on HOST A GAME");
	bust_netplay_input(n, BUST_PAD_CROSS);
	CHECK(n->screen == BUST_NP_WAIT && n->session_on && n->address_count > 0, "hosting: waiting, the address shown");
	CHECK(has_row(n, "WAITING FOR A PLAYER..."), "the wait's line");
	n->cursor = 0;
	bust_netplay_input(n, BUST_PAD_DOWN);
	CHECK(!strcmp(cursor_row(n), "CANCEL"), "the cursor on CANCEL alone (%s)", cursor_row(n));
	bust_netplay_input(n, BUST_PAD_CROSS);
	CHECK(n->screen == BUST_NP_MENU && !n->session_on, "CANCEL: back to the ways, the host stopped");

	/* an address typed, a bad one */
	for (int i = 0; i < BUST_NP_ROWS && strcmp(cursor_row(n), "JOIN AN ADDRESS") != 0; i++) {
		bust_netplay_input(n, BUST_PAD_DOWN);
	}
	bust_netplay_input(n, BUST_PAD_CROSS);
	CHECK(n->screen == BUST_NP_ENTER && bust_netplay_typing(n), "the address's entry");
	n->edit[0] = 0;
	n->place = 0;
	bust_netplay_type(n, "[fe80::1x", false, false, false);
	CHECK(!strcmp(n->edit, "[FE80::1X"), "typed in capitals (%s)", n->edit);
	bust_netplay_type(n, NULL, true, false, false);
	CHECK(!strcmp(n->edit, "[FE80::1"), "Backspace takes the last");
	bust_netplay_type(n, NULL, false, true, false);   /* no closing bracket: refused before any resolver is asked */
	CHECK(n->screen == BUST_NP_MESSAGE && !n->session_on, "an address that does not read: the message (%s)", n->message[0]);
	bust_netplay_input(n, BUST_PAD_CROSS);
	CHECK(n->screen == BUST_NP_MENU, "OK: back to the ways");
	bust_netplay_input(n, BUST_PAD_BACK);
	CHECK(!n->open && n->left, "BACK from the ways closes the screen");
}

/* A friend link opened with the game: once the presence is on, ADD A FRIEND with that player asked; a link that is not one,
 * or this device's own, says so. The presence on the loopback with no DHT node known: nothing leaves the machine. */
static void test_link(void)
{
	static bust_netplay n;
	memset(&n, 0, sizeof(n));
	hello(&n, "HOST", 1);
	n.identity_on = bust_net_identity_new(&n.identity);
	bust_netplay_open(&n);
	n.bt_state = BUST_BT_ABSENT;
	n.bt_state_at = ~0ull >> 1;
	CHECK(bust_presence_start(&n.pr, &n.identity, "HOST", 0), "the presence on");
	n.pr_boot = true;
	bust_net_identity other;
	bust_net_identity_new(&other);
	char link[BUST_FRIEND_LINK], said[160];
	bust_friend_link(other.pub, link);
	snprintf(said, sizeof(said), "Join me: %s", link);
	bust_netplay_link(&n, said);
	bust_netplay_pump(&n, 1000000);
	CHECK(n.open && n.screen == BUST_NP_ADD && bust_presence_asking(&n.pr) == 1 && !memcmp(n.pr.ask[0].pub, other.pub, 32),
		"a link: ADD A FRIEND, that player asked (screen %d, asking %d)", (int)n.screen, bust_presence_asking(&n.pr));
	bust_netplay_link(&n, "opengroove://friend/NOTAKEY");
	bust_netplay_pump(&n, 1100000);
	CHECK(n.screen == BUST_NP_MESSAGE, "a link that is not one says so");
	bust_friend_link(n.identity.pub, link);
	bust_netplay_link(&n, link);
	bust_netplay_pump(&n, 1200000);
	CHECK(n.screen == BUST_NP_MESSAGE && bust_presence_asking(&n.pr) == 1, "this device's own link asks no one");
	bust_netplay_close(&n);
	CHECK(!n.pr.on, "the presence off with the screen");
}

int main(void)
{
	test_lockstep();
	test_screen();
	test_link();
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
