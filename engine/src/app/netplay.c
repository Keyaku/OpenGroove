/* netplay.c — the NETWORK screen and a netplay session's life in the app. */
#include "netplay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL3/SDL.h>

#include "../game/frontend.h"
#include "../game/matcher.h"
#include "../net/portmap.h"
#include "../net/udp_link.h"
#include "../platform/sdl.h"
#include "qrcodegen.h"
#include "ui_record.h"
#include "../script/page.h"
#include "translate.h"

#define BT_STATE_EVERY_US 2000000u
#define BT_LIST_EVERY_US   500000u   /* the nearby list read again */

/* The rows' actions. */
typedef enum {
	ACT_NONE = 0,
	ACT_BT_HOST, ACT_BT_JOIN, ACT_LAN_HOST, ACT_LAN_JOIN, ACT_NET_HOST, ACT_NET_ADDRESS,
	ACT_ROOM_CREATE, ACT_ROOM_JOIN,
	ACT_CTRL_HOST, ACT_CTRL_JOIN,   /* a phone as a controller: wait for one, be one */
	ACT_LAN_WATCH,             /* a spectator: the local network's rounds that may be watched */
	ACT_PICK,                  /* a host found on the local network (the row's index in its list) */
	ACT_PICK_BT,               /* a nearby device (the row's index in the Bluetooth list) */
	ACT_RECENT,                /* a player met before, joined at its address (the row's index in the recent ones) */
	ACT_FRIEND,                /* a friend's page (the row's index in the friends) */
	ACT_ADD, ACT_MY_CODE, ACT_REQUESTS,
	ACT_INVITE, ACT_REMOVE, ACT_BACK,
	ACT_ENTER_FRIEND, ACT_PASTE_FRIEND,
	ACT_ADD_RECENT,            /* a recent player asked to be friends (the row's index in the recent ones) */
	ACT_COPY_LINK, ACT_SHOW_QR,
	ACT_ACCEPT, ACT_REFUSE,    /* a request's or an invitation's answer */
	ACT_CANCEL, ACT_OK
} np_act;

typedef struct {
	char label[64];
	char value[24];
	bool heading;
	bool line;                 /* a line of text, not selectable */
	bool enabled;
	np_act act;
	int index;
} np_row;

/* The address grid: digits, letters, the address's punctuation. */
static char const *const grid[4] = { "1234567890", "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ.:-_" };
enum { GRID_ROWS = 4, GRID_COLS = 10, ENTRY_PLACES = 20 };

static void row_add(np_row *const rows, int *const n, char const *const label, np_act const act, bool const enabled)
{
	if (*n >= BUST_NP_ROWS) {
		return;
	}
	np_row *const r = &rows[(*n)++];
	memset(r, 0, sizeof(*r));
	snprintf(r->label, sizeof(r->label), "%.63s", label);
	r->act = act;
	r->enabled = enabled;
}

static void row_heading(np_row *const rows, int *const n, char const *const label)
{
	row_add(rows, n, label, ACT_NONE, true);
	rows[*n - 1].heading = true;
}

static void row_line(np_row *const rows, int *const n, char const *const label)
{
	row_add(rows, n, label, ACT_NONE, true);
	rows[*n - 1].line = true;
}

static bool selectable(np_row const *const r) { return !r->heading && !r->line && r->enabled && r->act != ACT_NONE; }

static char const *title_of(bust_netplay const *const np)
{
	switch (np->way) {
	case BUST_NP_BLUETOOTH: return bust_text("net.bluetooth");
	case BUST_NP_LAN: return bust_text(BUST_NET_ADHOC ? "net.adhoc" : "net.lan");
	default: return bust_text("net.internet");
	}
}

/* A tally as the screens show it: wins - losses, and the draws when there are some. */
static void tally_text(bust_net_recent const *const e, char *const out, size_t const size)
{
	if (e->draws) {
		snprintf(out, size, "%u - %u - %u", (unsigned)e->wins, (unsigned)e->losses, (unsigned)e->draws);
	} else {
		snprintf(out, size, "%u - %u", (unsigned)e->wins, (unsigned)e->losses);
	}
}

/* The screen's rows now. */
/* --- friends: the list's file, the presence's life --- */

#define PR_RETRY_US 5000000u   /* a presence that could not start: tried again */

static void friends_load(bust_netplay *const np)
{
	np->friend_count = 0;
	FILE *const f = np->friends_path[0] ? fopen(np->friends_path, "r") : NULL;
	if (!f) {
		return;
	}
	char line[256];
	bool ok = fgets(line, sizeof(line), f) && !strncmp(line, "OGF1", 4);
	while (ok && np->friend_count < BUST_FRIENDS && fgets(line, sizeof(line), f)) {
		bust_net_friend e;
		memset(&e, 0, sizeof(e));
		bool good = strlen(line) > 65 && line[64] == ' ';
		for (int i = 0; i < 32 && good; i++) {
			unsigned v;
			good = sscanf(line + i * 2, "%2x", &v) == 1;
			e.pub[i] = (u8)v;
		}
		if (!good) {
			continue;
		}
		line[strcspn(line, "\r\n")] = 0;
		snprintf(e.name, sizeof(e.name), "%.15s", line + 65);
		np->friends[np->friend_count++] = e;
	}
	fclose(f);
}

static void friends_save(bust_netplay const *const np)
{
	if (!np->friends_path[0]) {
		return;
	}
	FILE *const f = fopen(np->friends_path, "w");
	if (!f) {
		bust_log("net: the friends could not be written to %s", np->friends_path);
		return;
	}
	fputs("OGF1\n", f);
	for (int i = 0; i < np->friend_count; i++) {
		for (int j = 0; j < 32; j++) {
			fprintf(f, "%02x", np->friends[i].pub[j]);
		}
		fprintf(f, " %s\n", np->friends[i].name);
	}
	fclose(f);
}

/* A friend in the list kept (new, or its name changed): the file written. */
static void friend_keep(bust_netplay *const np, u8 const pub[32], char const *const name)
{
	int i = 0;
	while (i < np->friend_count && memcmp(np->friends[i].pub, pub, 32) != 0) {
		i++;
	}
	if (i == np->friend_count) {
		if (np->friend_count == BUST_FRIENDS) {
			return;
		}
		memcpy(np->friends[np->friend_count++].pub, pub, 32);
		np->friends[i].name[0] = 0;
	} else if (!name || !name[0] || !strcmp(np->friends[i].name, name)) {
		return;
	}
	if (name && name[0]) {
		snprintf(np->friends[i].name, sizeof(np->friends[i].name), "%s", name);
	}
	friends_save(np);
}

static int friend_of(bust_netplay const *const np, u8 const pub[32])
{
	for (int i = 0; i < np->friend_count; i++) {
		if (!memcmp(np->friends[i].pub, pub, 32)) {
			return i;
		}
	}
	return -1;
}

/* The public DHT nodes a first run starts from (later runs start from the nodes saved), looked up off the main thread. */
static char const *const boot_names[] = {
	"router.bittorrent.com:6881", "dht.transmissionbt.com:6881", "router.utorrent.com:6881", "dht.libtorrent.org:25401"
};
enum { BOOT_NAMES = 4 };
static bust_addr boot_addr[BOOT_NAMES];
static bool boot_ok[BOOT_NAMES];
static SDL_AtomicInt boot_state;   /* 0 not asked, 1 under way, 2 done */

static int boot_resolve(void *const user)
{
	(void)user;
	char const *const env = getenv("BUST_DHT_BOOT");   /* other nodes (the tests' own), separated by commas */
	char other[256];
	snprintf(other, sizeof(other), "%s", env ? env : "");
	char *next = other;
	for (int i = 0; i < BOOT_NAMES; i++) {
		char const *name = boot_names[i];
		if (other[0]) {
			name = next;
			next += strcspn(next, ",");
			if (*next) {
				*next++ = 0;
			}
		}
		boot_ok[i] = name[0] && bust_addr_parse(name, 6881, &boot_addr[i]);
	}
	SDL_SetAtomicInt(&boot_state, 2);
	return 0;
}

/* The router asked to forward the presence's port (net/portmap.h), on a thread: the search and the requests block. One
 * mapping at a time; its removal on a thread of its own when the presence stops. */
#define PORTMAP_LEASE_S 3600
#define PORTMAP_RENEW_US 1800000000u
#define PORTMAP_WAIT_US 6000000u   /* the router's answer is waited for this long before friends are written to (a little over bust_portmap_add's longest) */
#define PORTMAP_QUIT_MS 1000       /* the program's end waits this long for the router at most */
static bust_portmap g_pm;
static u16 g_pm_port;
static SDL_AtomicInt g_pm_state;   /* 0 idle, 1 asking, 2 mapped, 3 refused, 4 removing */
static char g_pm_why[128];

static int portmap_work(void *const user)
{
	(void)user;
	bool const ok = bust_portmap_add(&g_pm, g_pm_port, PORTMAP_LEASE_S, g_pm_why, sizeof(g_pm_why));
	SDL_SetAtomicInt(&g_pm_state, ok ? 2 : 3);
	return 0;
}

static int portmap_unwork(void *const user)
{
	(void)user;
	bust_portmap_remove(&g_pm);
	SDL_SetAtomicInt(&g_pm_state, 0);
	return 0;
}

static void portmap_ask(u16 const port)
{
	int const st = SDL_GetAtomicInt(&g_pm_state);
	if (st == 1 || st == 4) {
		return;
	}
	g_pm_port = port;
	SDL_SetAtomicInt(&g_pm_state, 1);
	SDL_Thread *const t = SDL_CreateThread(portmap_work, "port mapping", NULL);
	if (t) {
		SDL_DetachThread(t);
	} else {
		SDL_SetAtomicInt(&g_pm_state, 3);
	}
}

static void portmap_drop(void)
{
	if (SDL_GetAtomicInt(&g_pm_state) != 2) {
		return;
	}
	SDL_SetAtomicInt(&g_pm_state, 4);
	SDL_Thread *const t = SDL_CreateThread(portmap_unwork, "port unmapping", NULL);
	if (t) {
		SDL_DetachThread(t);
	} else {
		SDL_SetAtomicInt(&g_pm_state, 0);
	}
}

/* Whether the forwarded port is the internet's way in: the router's public address is the one the DHT's nodes see. Behind
 * a second router (a carrier's) it is not, and announcing the inner one's port would hide the port that works. 1 yes, 0 no,
 * -1 not known yet. */
static int portmap_outside(bust_netplay const *const np)
{
	bust_addr seen, wan;
	if (!bust_dht_external(&np->pr.dht, false, &seen)) {
		return -1;
	}
	if (!g_pm.wan[0] || !bust_addr_parse(g_pm.wan, 0, &wan)) {
		return 1;   /* the router did not say */
	}
	bust_addr_set_port(&seen, 0);
	return bust_addr_equal(&seen, &wan);
}

/* The mapping's answer taken: the forwarded port announced from then on (net/presence.h `mapped_port`). */
static void portmap_pump(bust_netplay *const np)
{
	int const st = SDL_GetAtomicInt(&g_pm_state);
	u16 const port = bust_sock_port(np->pr.sock);
	if (st == 2 && g_pm_port == port && !np->pm_taken) {
		int const outside = portmap_outside(np);
		if (outside >= 0) {
			static char const *const ways[] = { "?", "PCP", "NAT-PMP", "UPnP" };
			np->pm_taken = true;
			np->pr.mapped_port = outside ? g_pm.ext : 0;
			np->pm_at = np->now;
			bust_log("net: the router forwards its UDP port %u to this device's %u (%s; its address %s%s)", (unsigned)g_pm.ext, (unsigned)port,
				ways[g_pm.way], g_pm.wan[0] ? g_pm.wan : "?", outside ? "" : ", behind another router: not announced");
		}
	} else if (st == 3 && !np->pm_told) {
		np->pm_told = true;
		bust_log("net: no port forwarded: %s", g_pm_why);
	}
	if (st == 2 && g_pm_port != port) {   /* the presence moved to another socket (an invitation took the last) */
		np->pr.mapped_port = 0;
		np->pm_asked = np->pm_taken = false;
		portmap_drop();
	} else if ((st == 0 && !np->pm_asked) || (st == 2 && np->pm_taken && np->now - np->pm_at > PORTMAP_RENEW_US)) {
		np->pm_asked = true;
		np->pm_taken = false;   /* renewed, the port announced stays until the answer */
		portmap_ask(port);
	}
}

static void presence_stop(bust_netplay *const np)
{
	if (!np->pr.on) {
		return;
	}
	portmap_drop();
	if (np->dht_path[0]) {
		static char text[16384];
		int const n = bust_dht_save(&np->pr.dht, text, sizeof(text));
		if (n > 5) {   /* only when some answered */
			FILE *const f = fopen(np->dht_path, "w");
			if (f) {
				fwrite(text, 1, (size_t)n, f);
				fclose(f);
			}
		}
	}
	bust_presence_stop(&np->pr);
}

static void presence_start(bust_netplay *const np)
{
	if (np->pr.on || np->no_presence || !np->identity_on || np->now < np->pr_retry_at) {
		return;
	}
	if (!bust_presence_start(&np->pr, &np->identity, np->hello.name, 0)) {
		np->pr_retry_at = np->now + PR_RETRY_US;
		return;
	}
	np->pr_boot = false;
	np->pr_started = np->now;
	np->pm_asked = np->pm_told = np->pm_taken = false;
	for (int i = 0; i < np->friend_count; i++) {
		bust_presence_add(&np->pr, np->friends[i].pub, np->friends[i].name);
	}
	FILE *const f = np->dht_path[0] ? fopen(np->dht_path, "r") : NULL;
	if (f) {
		static char text[16384];
		size_t const n = fread(text, 1, sizeof(text) - 1, f);
		text[n] = 0;
		fclose(f);
		bust_dht_load(&np->pr.dht, text);
	}
	if (SDL_CompareAndSwapAtomicInt(&boot_state, 0, 1)) {
		SDL_Thread *const t = SDL_CreateThread(boot_resolve, "dht bootstrap", NULL);
		if (t) {
			SDL_DetachThread(t);
		} else {
			SDL_SetAtomicInt(&boot_state, 0);
		}
	}
	char code[BUST_FRIEND_CODE + 3];
	bust_friend_code_shown(np->pr.code, code);
	bust_log("net: friends: on port %u, %d friends, %d DHT nodes known, friend code %s", (unsigned)bust_sock_port(np->pr.sock),
		np->friend_count, np->pr.dht.pool_count, code);
}

static int build(bust_netplay const *const np, np_row *const rows, char *const title, int const title_size)
{
	int n = 0;
	char t[96];
	switch (np->screen) {
	case BUST_NP_MENU:
		snprintf(title, (size_t)title_size, "%s", bust_text("net.title_beta"));
		if (np->identity_on && !np->no_presence) {
			row_heading(rows, &n, bust_text("net.friends"));
			for (int i = 0; i < np->friend_count && n < BUST_NP_ROWS - 24; i++) {
				int const k = bust_presence_find(&np->pr, np->friends[i].pub);
				row_add(rows, &n, np->friends[i].name[0] ? np->friends[i].name : "?", ACT_FRIEND, true);
				rows[n - 1].index = i;
				snprintf(rows[n - 1].value, sizeof(rows[n - 1].value), "%s", bust_presence_online(&np->pr, k) ? bust_text("net.online") : "");
			}
			if (np->pr.req_count) {
				row_add(rows, &n, bust_text("net.requests"), ACT_REQUESTS, true);
				snprintf(rows[n - 1].value, sizeof(rows[n - 1].value), "%d", np->pr.req_count);
			}
			row_add(rows, &n, bust_text("net.add_friend"), ACT_ADD, np->friend_count < BUST_FRIENDS);
			row_add(rows, &n, bust_text("net.my_code"), ACT_MY_CODE, np->pr.on);
		}
		if (BUST_NET_ADHOC) {   /* the radio's games alone: no router, no internet, no Bluetooth there */
			row_heading(rows, &n, bust_text("net.adhoc"));
			if (np->radio_on) {
				row_add(rows, &n, bust_text("net.host"), ACT_LAN_HOST, true);
				row_add(rows, &n, bust_text("net.join"), ACT_LAN_JOIN, true);
				row_add(rows, &n, bust_text("net.watch"), ACT_LAN_WATCH, true);
			} else {
				row_line(rows, &n, bust_text("net.radio_off"));
			}
			break;
		}
		int joinable = 0;
		for (int i = 0; i < np->recents.count; i++) {
			joinable += np->recents.e[i].address[0] != 0;
		}
		if (joinable) {
			row_heading(rows, &n, bust_text("net.recent"));
			for (int i = 0; i < np->recents.count; i++) {
				bust_net_recent const *const e = &np->recents.e[i];
				if (!e->address[0]) {
					continue;
				}
				row_add(rows, &n, e->name[0] ? e->name : "?", ACT_RECENT, true);
				rows[n - 1].index = i;
				tally_text(e, rows[n - 1].value, sizeof(rows[n - 1].value));
			}
		}
		row_heading(rows, &n, bust_text("net.bluetooth"));
		if (np->bt_state == BUST_BT_READY) {
			row_add(rows, &n, bust_text("net.host"), ACT_BT_HOST, true);
			row_add(rows, &n, bust_text("net.join"), ACT_BT_JOIN, true);
		} else {
			row_line(rows, &n, bust_text(np->bt_state == BUST_BT_OFF ? "net.bt_off" : "net.bt_none"));
		}
		row_heading(rows, &n, bust_text("net.lan"));
		row_add(rows, &n, bust_text("net.host"), ACT_LAN_HOST, true);
		row_add(rows, &n, bust_text("net.join"), ACT_LAN_JOIN, true);
		row_add(rows, &n, bust_text("net.watch"), ACT_LAN_WATCH, true);
		row_heading(rows, &n, bust_text("net.internet"));
		if (np->server[0]) {
			row_add(rows, &n, bust_text("net.room_create"), ACT_ROOM_CREATE, true);
			row_add(rows, &n, bust_text("net.room_join"), ACT_ROOM_JOIN, true);
		} else {
			row_line(rows, &n, bust_text("net.no_server"));
		}
		row_add(rows, &n, bust_text("net.host_port"), ACT_NET_HOST, true);
		row_add(rows, &n, bust_text("net.join_address"), ACT_NET_ADDRESS, true);
		row_heading(rows, &n, bust_text("net.controller"));
		row_add(rows, &n, bust_text("net.ctrl_host"), ACT_CTRL_HOST, true);
		row_add(rows, &n, bust_text("net.ctrl_join"), ACT_CTRL_JOIN, true);
		break;
	case BUST_NP_FIND:
		snprintf(title, (size_t)title_size, "%s", title_of(np));
		int listed = 0;
		if (np->way == BUST_NP_LAN) {   /* the hosts waiting for what this device is: a player, or a controller */
			for (int i = 0; i < np->lan.count; i++) {
				bust_found_host const *const h = &np->lan.host[i];
				if (h->controller != (np->ctrl == 2) || (np->watch && !h->watchable)) {
					continue;
				}
				bool const open = (np->watch || !h->busy) && h->proto == BUST_NET_PROTO;
				row_add(rows, &n, h->name[0] ? h->name : "?", ACT_PICK, open);
				rows[n - 1].index = i;
				snprintf(rows[n - 1].value, sizeof(rows[n - 1].value), "%s", h->proto != BUST_NET_PROTO ? bust_text("net.other_version")
					: h->busy && !np->watch ? bust_text("net.busy") : "");
				listed++;
			}
		}
		if (np->way == BUST_NP_BLUETOOTH || np->ctrl == 2) {   /* a controller looks both ways */
			for (int i = 0; i < np->bt_count; i++) {
				row_add(rows, &n, np->bt[i].name[0] ? np->bt[i].name : "?", ACT_PICK_BT, true);
				rows[n - 1].index = i;
				snprintf(rows[n - 1].value, sizeof(rows[n - 1].value), "%s", np->ctrl == 2 ? bust_text("net.bluetooth") : "");
				listed++;
			}
		}
		if (listed == 0) {
			row_line(rows, &n, bust_text("net.searching"));
		}
		row_add(rows, &n, bust_text("net.cancel"), ACT_CANCEL, true);
		break;
	case BUST_NP_WAIT:
		snprintf(title, (size_t)title_size, "%s", title_of(np));
		if (np->rz_on) {
			if (np->rz.kind == BUST_RZ_CREATE && np->rz.code[0]) {
				snprintf(t, sizeof(t), "%s  %s", bust_tr_text("net.room_code"), np->rz.code);
				row_line(rows, &n, t);
				row_line(rows, &n, bust_text("net.give_code"));
			} else {
				row_line(rows, &n, bust_text(np->rz.state == BUST_RZ_ASKING ? "net.asking" : "net.looking"));
			}
			row_add(rows, &n, bust_text("net.cancel"), ACT_CANCEL, true);
			break;
		}
		row_line(rows, &n, bust_text(np->ctrl == 1 ? "net.ctrl_waiting" : "net.waiting"));
		if (np->ctrl == 1) {
			row_line(rows, &n, bust_text("net.ctrl_how"));
		}
		if (np->way == BUST_NP_BLUETOOTH) {
			snprintf(t, sizeof(t), "%s", bust_text("net.bt_wait"));
			row_line(rows, &n, t);
		} else {
			for (int i = 0; i < np->address_count; i++) {
				row_line(rows, &n, np->addresses[i]);
			}
			if (np->way == BUST_NP_INTERNET) {
				row_line(rows, &n, bust_text("net.forward"));
			}
		}
		row_add(rows, &n, bust_text("net.cancel"), ACT_CANCEL, true);
		break;
	case BUST_NP_JOIN:
		snprintf(title, (size_t)title_size, "%s", title_of(np));
		snprintf(t, sizeof(t), "%s", bust_text("net.connecting"));
		row_line(rows, &n, t);
		if (np->session_on && np->session.link) {
			row_line(rows, &n, np->session.link->what);
		} else if (np->rz_on) {
			snprintf(t, sizeof(t), "%s  %s", bust_tr_text("net.room_code"), np->rz.code);
			row_line(rows, &n, t);
		} else if (np->bt_joining) {
			row_line(rows, &n, np->bt_target.name);
		}
		row_add(rows, &n, bust_text("net.cancel"), ACT_CANCEL, true);
		break;
	case BUST_NP_MESSAGE:
		snprintf(title, (size_t)title_size, "%s", bust_text("net.title"));
		for (int i = 0; i < 2; i++) {
			if (np->message[i][0]) {
				row_line(rows, &n, np->message[i]);
			}
		}
		row_add(rows, &n, bust_text("net.ok"), ACT_OK, true);
		break;
	case BUST_NP_ENTER:
		snprintf(title, (size_t)title_size, "%s", bust_text(np->entering_friend ? "net.enter_friend" : np->entering_code ? "net.enter_code" : "net.enter_address"));
		break;
	case BUST_NP_FRIEND: {
		bust_net_friend const *const fr = np->friend_sel < np->friend_count ? &np->friends[np->friend_sel] : NULL;
		snprintf(title, (size_t)title_size, "%s", bust_text("net.friends"));
		if (fr) {
			row_line(rows, &n, fr->name[0] ? fr->name : "?");
			int const k = bust_presence_find(&np->pr, fr->pub);
			bool const there = bust_presence_online(&np->pr, k);
			row_line(rows, &n, bust_text(there ? "net.online" : "net.not_here"));
			char code[BUST_FRIEND_CODE + 1], shown[BUST_FRIEND_CODE + 3];
			bust_friend_code(fr->pub, code);
			bust_friend_code_shown(code, shown);
			snprintf(t, sizeof(t), "%s  %s", bust_tr_text("net.friend_code"), shown);
			row_line(rows, &n, t);
			row_add(rows, &n, bust_text("net.invite"), ACT_INVITE, there && np->pr.inviting < 0 && np->pr.invited < 0);
			row_add(rows, &n, bust_text("net.remove"), ACT_REMOVE, true);
		}
		row_add(rows, &n, bust_text("net.back"), ACT_BACK, true);
		break;
	}
	case BUST_NP_ADD:
		snprintf(title, (size_t)title_size, "%s", bust_text("net.add_friend"));
		row_add(rows, &n, bust_text("net.enter_friend_row"), ACT_ENTER_FRIEND, np->pr.on);
		row_add(rows, &n, bust_text("net.paste_friend"), ACT_PASTE_FRIEND, np->pr.on);
		if (bust_presence_asking(&np->pr)) {
			row_line(rows, &n, bust_text("net.asking_friend"));
		}
		int addable = 0;
		for (int i = 0; i < np->recents.count; i++) {
			if (friend_of(np, np->recents.e[i].key) < 0) {
				if (!addable++) {
					row_heading(rows, &n, bust_text("net.recent"));
				}
				row_add(rows, &n, np->recents.e[i].name[0] ? np->recents.e[i].name : "?", ACT_ADD_RECENT, np->pr.on);
				rows[n - 1].index = i;
			}
		}
		row_add(rows, &n, bust_text("net.back"), ACT_BACK, true);
		break;
	case BUST_NP_MY_CODE: {
		snprintf(title, (size_t)title_size, "%s", bust_text("net.my_code"));
		char shown[BUST_FRIEND_CODE + 3];
		bust_friend_code_shown(np->pr.code, shown);
		row_line(rows, &n, shown);
		row_line(rows, &n, bust_text("net.give_friend_code"));
		row_add(rows, &n, bust_text("net.show_qr"), ACT_SHOW_QR, np->identity_on);
		row_add(rows, &n, bust_text("net.copy_link"), ACT_COPY_LINK, np->pr.on);
		row_add(rows, &n, bust_text("net.back"), ACT_BACK, true);
		break;
	}
	case BUST_NP_QR:
		snprintf(title, (size_t)title_size, "%s", bust_text("net.my_code"));
		row_add(rows, &n, bust_text("net.back"), ACT_BACK, true);
		break;
	case BUST_NP_REQUEST:
		snprintf(title, (size_t)title_size, "%s", bust_text("net.add_friend"));
		if (np->pr.req_count) {
			bust_pr_request const *const q = &np->pr.req[0];
			row_line(rows, &n, q->name[0] ? q->name : "?");
			row_line(rows, &n, bust_text("net.wants_friend"));
			char code[BUST_FRIEND_CODE + 1], shown[BUST_FRIEND_CODE + 3];
			bust_friend_code(q->pub, code);
			bust_friend_code_shown(code, shown);
			snprintf(t, sizeof(t), "%s  %s", bust_tr_text("net.friend_code"), shown);
			row_line(rows, &n, t);
			row_add(rows, &n, bust_text("net.accept"), ACT_ACCEPT, true);
			row_add(rows, &n, bust_text("net.refuse"), ACT_REFUSE, true);
		} else {
			row_add(rows, &n, bust_text("net.back"), ACT_BACK, true);
		}
		break;
	case BUST_NP_INVITED:
	case BUST_NP_INVITING: {
		snprintf(title, (size_t)title_size, "%s", bust_text("net.friends"));
		int const k = np->screen == BUST_NP_INVITED ? np->pr.invited : np->pr.inviting;
		char const *const who = k >= 0 && np->pr.f[k].name[0] ? np->pr.f[k].name : "?";
		if (np->screen == BUST_NP_INVITED) {
			row_line(rows, &n, who);
			row_line(rows, &n, bust_text("net.invites"));
			row_add(rows, &n, bust_text("net.accept"), ACT_ACCEPT, k >= 0);
			row_add(rows, &n, bust_text("net.decline"), ACT_REFUSE, true);
		} else {
			snprintf(t, sizeof(t), "%s %s", bust_tr_text("net.waiting_for"), who);
			row_line(rows, &n, t);
			row_add(rows, &n, bust_text("net.cancel"), ACT_CANCEL, true);
		}
		break;
	}
	case BUST_NP_WATCHING:
		snprintf(title, (size_t)title_size, "%s", bust_text("net.title"));
		snprintf(t, sizeof(t), "%s %s", bust_tr_text("net.watching"), np->session.hello_got ? np->session.theirs.name : "?");
		row_line(rows, &n, t);
		row_line(rows, &n, bust_text("net.next_round"));
		row_add(rows, &n, bust_text("net.cancel"), ACT_CANCEL, true);
		break;
	}
	return n;
}

static void cursor_fix(bust_netplay *const np)
{
	np_row rows[BUST_NP_ROWS];
	char title[64];
	int const n = build(np, rows, title, sizeof(title));
	if (n == 0) {
		np->cursor = 0;
		return;
	}
	if (np->cursor >= n) {
		np->cursor = n - 1;
	}
	if (np->cursor < 0) {
		np->cursor = 0;
	}
	if (selectable(&rows[np->cursor])) {
		return;
	}
	for (int i = 0; i < n; i++) {
		int const k = (np->cursor + i) % n;
		if (selectable(&rows[k])) {
			np->cursor = k;
			return;
		}
	}
}

static void go(bust_netplay *const np, bust_np_screen const s)
{
	if (s != np->screen) {
		np->bt_retry = 0;   /* the row's message left: nothing to go on with */
	}
	np->screen = s;
	np->cursor = 0;
	cursor_fix(np);
}

static void message(bust_netplay *const np, char const *const a, char const *const b)
{
	snprintf(np->message[0], sizeof(np->message[0]), "%.79s", a ? a : "");
	snprintf(np->message[1], sizeof(np->message[1]), "%.79s", b ? b : "");
	np->open = true;
	go(np, BUST_NP_MESSAGE);
}

/* Everything this side started, stopped; the screen stays as it is. */
/* A session's Bluetooth link broke (net/session.h: the session waits for a new one): the host offers the service again and
 * takes the next guest, the guest connects again to the same device; the session checks that the new link is its own. */
static void relink_stop(bust_netplay *const np)
{
	if (!np->bt_relinking) {
		return;
	}
	if (np->session.side == 0) {
		bust_bt_host_stop();
	} else {
		bust_bt_connect_cancel();
	}
	np->bt_relinking = false;
}

static void relink_bt(bust_netplay *const np)
{
	char why[96] = "";
	if (np->session.side == 0) {
		if (!np->bt_relinking) {
			if (np->now - np->bt_relink_at < 1000000u) {
				return;
			}
			np->bt_relink_at = np->now;
			np->bt_relinking = bust_bt_host_start(np->hello.name, why, sizeof(why));
			if (!np->bt_relinking) {
				return;
			}
			bust_log("net: offering the game again for the other player's device");
		}
		bust_link *const l = bust_bt_host_accept();
		if (l) {
			relink_stop(np);
			bust_session_relink(&np->session, l);
		}
		return;
	}
	if (!np->bt_relinking) {
		bust_log("net: connecting again to %s", np->bt_target.name);
	}
	np->bt_relinking = true;
	bool done = false;
	bust_link *const l = bust_bt_connect(&np->bt_target, &done, why, sizeof(why));
	if (done) {
		np->bt_relinking = false;   /* a link, or a try that failed: the next pass tries again while the session waits */
		if (l) {
			bust_session_relink(&np->session, l);
		}
	}
}

static void stop_all(bust_netplay *const np)
{
	if (np->session_on) {
		if (np->session.state != BUST_SESSION_CLOSED) {
			bust_session_leave(&np->session, BUST_NET_WHY_QUIT);
		}
		bust_session_free(&np->session);
		np->session_on = false;
	}
	if (np->bt_hosting) {
		bust_bt_host_stop();
		np->bt_hosting = false;
	}
	if (np->bt_joining) {
		bust_bt_connect_cancel();
		np->bt_joining = false;
	}
	if (np->bt_scanning) {
		bust_bt_scan_stop();
		np->bt_scanning = false;
	}
	np->bt_retry = 0;
	np->bt_ctrl_wait = false;
	relink_stop(np);
	if (np->lan_on) {
		bust_discover_stop(&np->lan);
		np->lan_on = false;
	}
	if (np->rz_on) {
		bust_rz_stop(&np->rz);
		np->rz_on = false;
	}
	np->select_on = false;
	np->round_wait = false;
	np->end_sent = false;
	np->ctrl = 0;
	np->watch = false;
	np->more_on = false;
	for (int i = 0; i < BUST_NP_WATCHERS; i++) {
		if (np->watcher_on[i]) {
			bust_session_leave(&np->watcher[i], BUST_NET_WHY_QUIT);
			bust_session_free(&np->watcher[i]);
			np->watcher_on[i] = false;
		}
	}
}

static void begin_session(bust_netplay *const np, bust_link *const link, int const side)
{
	np->hello.nonce = (u32)(np->now ^ (np->now >> 32)) * 2654435761u ^ (u32)(uintptr_t)link;
	bust_session_begin(&np->session, link, side, &np->hello, np->identity_on ? &np->identity : NULL);
	if (np->ctrl) {
		bust_session_set_controller(&np->session);
	}
	if (np->watch) {
		bust_session_set_spectator(&np->session);
	}
	np->session_on = true;
	np->closed_seen = false;
	np->joined[0] = 0;   /* set by the caller that joined at an address */
	np->met = false;
}

/* The host's spectators: once its guest is in, its UDP link takes more (the beacon says the round may be watched); each
 * new one a session of its own; the closed ones go. */
static void watchers_pump(bust_netplay *const np, u64 const now_us)
{
	bust_session *const s = &np->session;
	if (s->side != 0 || np->ctrl || np->watch || !bust_session_open(s) || !bust_udp_link_is(s->link)) {
		return;
	}
	if (!np->more_on) {
		np->more_on = true;
		bust_udp_link_more(s->link, true);
		u8 beacon[BUST_UDP_BEACON_MAX];
		int const n = bust_beacon_write(beacon, sizeof(beacon), np->hello.edition, BUST_BEACON_BUSY | BUST_BEACON_WATCHABLE,
			bust_udp_link_port(s->link), np->hello.name, np->hello.version);
		bust_udp_link_set_beacon(s->link, beacon, n);
		bust_log("net: spectators may join (UDP port %u)", (unsigned)bust_udp_link_port(s->link));
	}
	bust_link *l;
	while ((l = bust_udp_link_take_more(s->link)) != NULL) {
		int i = 0;
		while (i < BUST_NP_WATCHERS && np->watcher_on[i]) {
			i++;
		}
		if (i == BUST_NP_WATCHERS) {
			bust_link_free(l);
			continue;
		}
		bust_msg_hello h = np->hello;
		h.nonce ^= 0x5bd1e995u * (u32)(i + 1);
		bust_session_begin(&np->watcher[i], l, 0, &h, np->identity_on ? &np->identity : NULL);
		bust_session_set_spectator(&np->watcher[i]);
		np->watcher_on[i] = true;
		np->watcher_round[i] = 0;
		bust_log("net: a spectator joins (%s)", l->what);
	}
	for (int i = 0; i < BUST_NP_WATCHERS; i++) {
		if (!np->watcher_on[i]) {
			continue;
		}
		bust_session_pump(&np->watcher[i], now_us);
		bust_net_out o;
		while (bust_session_battle_in(&np->watcher[i], &o)) {
			/* a spectator sends no battle items */
		}
		if (np->watcher[i].state == BUST_SESSION_CLOSED) {
			bust_log("net: a spectator left (%s)", np->watcher[i].why_text);
			bust_session_free(&np->watcher[i]);
			np->watcher_on[i] = false;
		}
	}
}

/* The session past its handshake: its player among the recent ones (to the front, the address it was joined at kept). */
static void meet(bust_netplay *const np)
{
	bust_session const *const s = &np->session;
	np->met = true;
	if (!s->keyed || np->watch || np->ctrl) {
		return;   /* a round watched or a controller is no opponent */
	}
	bust_net_recent_meet(&np->recents, s->their_id, s->theirs.name, np->joined[0] ? np->joined : NULL, (u64)time(NULL));
	if (friend_of(np, s->their_id) >= 0) {
		friend_keep(np, s->their_id, s->theirs.name);
	}
	if (np->recent_path[0] && !bust_net_recent_save(&np->recents, np->recent_path)) {
		bust_log("net: the recent players could not be written to %s", np->recent_path);
	}
	bust_net_recent const *const e = bust_net_recent_find(&np->recents, s->their_id);
	if (e && (e->wins || e->losses || e->draws)) {
		bust_log("net: %s again: %u won, %u lost, %u drawn", e->name, (unsigned)e->wins, (unsigned)e->losses, (unsigned)e->draws);
	}
}

bust_net_recent const *bust_netplay_rival(bust_netplay const *const np)
{
	if (!np->session_on || !np->met || !np->session.keyed) {
		return NULL;
	}
	return bust_net_recent_find((bust_net_recents *)&np->recents, np->session.their_id);
}

void bust_netplay_round_result(bust_netplay *const np, int const result)
{
	if (!np->session_on || !np->session.keyed) {
		return;
	}
	bust_net_recent_result(&np->recents, np->session.their_id, result);
	if (np->recent_path[0]) {
		bust_net_recent_save(&np->recents, np->recent_path);
	}
}

void bust_netplay_open(bust_netplay *const np)
{
	stop_all(np);
	friends_load(np);
	np->open = true;
	np->left = false;
	np->cue = 0;
	np->bt_state_at = 0;
	np->bt_state = bust_bt_state_now();
	np->radio_on = bust_net_radio_on();
	go(np, BUST_NP_MENU);
}

void bust_netplay_link(bust_netplay *const np, char const *const link)
{
	snprintf(np->link, sizeof(np->link), "%s", link ? link : "");
}

/* A link waiting: asked once the presence can. */
bool bust_netplay_friend_test(bust_netplay *const np, char const *const who)
{
	char code[BUST_FRIEND_CODE + 1] = "";
	u8 pub[32];
	bool const link = bust_friend_link_parse(who, pub);
	if (who[0] && !link && !bust_friend_code_parse(who, code)) {
		return false;
	}
	bust_netplay_open(np);
	np->friend_test = who[0] ? BUST_NP_INVITES : BUST_NP_ACCEPTS;
	presence_start(np);
	return !who[0] || (link ? bust_presence_ask_key(&np->pr, pub) : bust_presence_ask_code(&np->pr, code));
}

static void take_link(bust_netplay *const np)
{
	if (!np->link[0] || !np->pr.on || !np->open) {
		return;
	}
	u8 pub[32];
	bool const ok = bust_friend_link_parse(np->link, pub);
	np->link[0] = 0;
	if (!ok || !memcmp(pub, np->identity.pub, 32)) {
		message(np, bust_text("net.bad_code"), NULL);
		return;
	}
	if (friend_of(np, pub) < 0) {
		bust_presence_ask_key(&np->pr, pub);
	}
	go(np, BUST_NP_ADD);
}

/* The Wi-Fi's broadcasts and multicasts (Android's lock), on while something listens for them: a search, the friends'
 * presence, a host on UDP (the probes of those who join or watch); its power saving off while a session runs on it. */
static void hear_network(bust_netplay *const np)
{
	bool const on_udp = np->session_on && bust_udp_link_is(np->session.link);
	bool const want = np->lan_on || np->pr.on || (on_udp && np->session.side == 0);
	if (want != np->hearing) {
		np->hearing = want;
		bust_net_multicast(want);
	}
	if (on_udp != np->awake) {
		np->awake = on_udp;
		bust_net_wifi_awake(on_udp);
	}
}

void bust_netplay_close(bust_netplay *const np)
{
	stop_all(np);
	presence_stop(np);
	np->open = false;
	hear_network(np);
}

/* Waits while the router is asked (state 1) or told to forget the port (4), `ms` at most. */
static void portmap_settle(int ms)
{
	for (int st = SDL_GetAtomicInt(&g_pm_state); (st == 1 || st == 4) && ms > 0; st = SDL_GetAtomicInt(&g_pm_state), ms -= 10) {
		SDL_Delay(10);
	}
}

void bust_netplay_quit(bust_netplay *const np)
{
	if (!np->open && !np->session_on && !np->pr.on) {
		return;
	}
	portmap_settle(PORTMAP_QUIT_MS / 2);   /* an answer still on its way would leave the port forwarded */
	bust_netplay_close(np);
	portmap_settle(PORTMAP_QUIT_MS / 2);
}

/* The local addresses a host is reached at, with its port. */
static void host_addresses(bust_netplay *const np, u16 const port)
{
	char list[4][48];
	int const n = bust_net_local_addresses(list, 4);
	np->address_count = 0;
	if (BUST_NET_ADHOC) {   /* the other console finds this one; nothing is typed */
		return;
	}
	for (int i = 0; i < n && np->address_count < 4; i++) {
		snprintf(np->addresses[np->address_count++], sizeof(np->addresses[0]), "%.15s %.24s:%u", bust_tr_text("net.address"), list[i], (unsigned)port);
	}
	if (np->address_count == 0) {
		snprintf(np->addresses[np->address_count++], sizeof(np->addresses[0]), "%s %u", bust_tr_text("net.port"), (unsigned)port);
	}
}

bool bust_netplay_host_udp(bust_netplay *const np, u16 const port)
{
	bust_link *const l = bust_udp_link_host(port);
	if (!l) {
		return false;
	}
	u8 beacon[BUST_UDP_BEACON_MAX];
	int const n = bust_beacon_write(beacon, sizeof(beacon), np->hello.edition, np->ctrl == 1 ? BUST_BEACON_CONTROLLER : 0, bust_udp_link_port(l),
		np->hello.name, np->hello.version);
	bust_udp_link_set_beacon(l, beacon, n);
	begin_session(np, l, 0);
	host_addresses(np, bust_udp_link_port(l));
	bust_log("net: hosting on UDP port %u", (unsigned)bust_udp_link_port(l));
	return true;
}

bool bust_netplay_join_udp(bust_netplay *const np, char const *const address)
{
	bust_addr to;
	if (!bust_addr_parse(address, BUST_NET_PORT, &to)) {
		return false;
	}
	bust_link *const l = bust_udp_link_connect(&to);
	if (!l) {
		return false;
	}
	begin_session(np, l, 1);
	bust_addr_text(&to, np->joined, sizeof(np->joined));
	bust_log("net: joining %s", address);
	return true;
}

static void act(bust_netplay *const np, np_row const *const r)
{
	char why[96] = "";
	switch (r->act) {
	case ACT_BT_HOST:
		np->way = BUST_NP_BLUETOOTH;
		if (!bust_bt_host_start(np->hello.name, why, sizeof(why))) {
			message(np, bust_text("net.cannot_host"), why);
			np->bt_retry = bust_bt_permitted() ? 0 : (int)r->act;   /* the system's dialog is up: on with it once allowed */
			return;
		}
		np->bt_hosting = true;
		go(np, BUST_NP_WAIT);
		return;
	case ACT_BT_JOIN:
		np->way = BUST_NP_BLUETOOTH;
		if (!bust_bt_scan_start(why, sizeof(why))) {
			message(np, bust_text("net.cannot_search"), why);
			np->bt_retry = bust_bt_permitted() ? 0 : (int)r->act;
			return;
		}
		np->bt_scanning = true;
		np->bt_count = 0;
		np->bt_listed_at = np->now;
		go(np, BUST_NP_FIND);
		return;
	case ACT_LAN_HOST: case ACT_NET_HOST:
		np->way = r->act == ACT_LAN_HOST ? BUST_NP_LAN : BUST_NP_INTERNET;
		if (!bust_netplay_host_udp(np, BUST_NET_PORT) && !bust_netplay_host_udp(np, 0)) {
			message(np, bust_text("net.cannot_host"), bust_text("net.no_port"));
			return;
		}
		go(np, BUST_NP_WAIT);
		return;
	case ACT_LAN_JOIN:
		np->way = BUST_NP_LAN;
		np->lan_on = bust_discover_start(&np->lan, BUST_NET_PORT);
		if (!np->lan_on) {
			message(np, bust_text("net.cannot_search"), NULL);
			return;
		}
		go(np, BUST_NP_FIND);
		return;
	case ACT_NET_ADDRESS: case ACT_ROOM_JOIN:
		np->way = BUST_NP_INTERNET;
		np->entering_code = r->act == ACT_ROOM_JOIN;
		np->entering_friend = false;
		np->place = (int)strlen(np->entering_code ? np->code : np->edit);
		np->gx = np->gy = 0;
		go(np, BUST_NP_ENTER);
		return;
	case ACT_ROOM_CREATE:
		np->way = BUST_NP_INTERNET;
		if (!bust_rz_start(&np->rz, np->server, BUST_RZ_CREATE, NULL, &np->hello)) {
			message(np, bust_text("net.cannot_host"), np->rz.error);
			bust_rz_stop(&np->rz);
			return;
		}
		np->rz_on = true;
		go(np, BUST_NP_WAIT);
		return;
	case ACT_PICK:
		if (np->way == BUST_NP_LAN && r->index < np->lan.count) {
			bust_found_host const h = np->lan.host[r->index];
			bust_link *const l = bust_udp_link_connect_from(bust_discover_take(&np->lan), &h.addr);
			np->lan_on = false;
			if (!l) {
				message(np, bust_text("net.cannot_join"), NULL);
				return;
			}
			if (np->bt_scanning) {
				bust_bt_scan_stop();
				np->bt_scanning = false;
			}
			begin_session(np, l, 1);
			if (!BUST_NET_ADHOC) {   /* there a player met before is found again, not called at an address */
				bust_addr_text(&h.addr, np->joined, sizeof(np->joined));
			}
			go(np, BUST_NP_JOIN);
		}
		return;
	case ACT_PICK_BT:
		if (r->index < np->bt_count) {
			np->bt_target = np->bt[r->index];
			bust_bt_scan_stop();   /* a search slows a connection down */
			np->bt_scanning = false;
			if (np->lan_on) {
				bust_discover_stop(&np->lan);
				np->lan_on = false;
			}
			np->way = BUST_NP_BLUETOOTH;
			np->bt_joining = true;
			go(np, BUST_NP_JOIN);
		}
		return;
	case ACT_LAN_WATCH:
		np->way = BUST_NP_LAN;
		np->watch = true;
		np->lan_on = bust_discover_start(&np->lan, BUST_NET_PORT);
		if (!np->lan_on) {
			np->watch = false;
			message(np, bust_text("net.cannot_search"), NULL);
			return;
		}
		go(np, BUST_NP_FIND);
		return;
	case ACT_CTRL_HOST:
		/* the local network and Bluetooth at once: the first to bring a controller wins */
		np->ctrl = 1;
		np->way = BUST_NP_LAN;
		if (!bust_netplay_host_udp(np, BUST_NET_PORT) && !bust_netplay_host_udp(np, 0)) {
			np->ctrl = 0;
			message(np, bust_text("net.cannot_host"), bust_text("net.no_port"));
			return;
		}
		if (np->bt_state == BUST_BT_READY) {
			np->bt_hosting = bust_bt_host_start(np->hello.name, why, sizeof(why));
			np->bt_ctrl_wait = !np->bt_hosting && !bust_bt_permitted();
		}
		go(np, BUST_NP_WAIT);
		return;
	case ACT_CTRL_JOIN:
		np->ctrl = 2;
		np->way = BUST_NP_LAN;
		np->lan_on = bust_discover_start(&np->lan, BUST_NET_PORT);
		if (np->bt_state == BUST_BT_READY && bust_bt_scan_start(why, sizeof(why))) {
			np->bt_scanning = true;
			np->bt_count = 0;
			np->bt_listed_at = np->now;
		}
		np->bt_ctrl_wait = np->bt_state == BUST_BT_READY && !np->bt_scanning && !bust_bt_permitted();
		if (!np->lan_on && !np->bt_scanning && !np->bt_ctrl_wait) {
			np->ctrl = 0;
			message(np, bust_text("net.cannot_search"), NULL);
			return;
		}
		go(np, BUST_NP_FIND);
		return;
	case ACT_RECENT:
		if (r->index < np->recents.count && np->recents.e[r->index].address[0]) {
			char address[BUST_NET_RECENT_ADDRESS];
			snprintf(address, sizeof(address), "%s", np->recents.e[r->index].address);
			np->way = BUST_NP_INTERNET;
			if (!bust_netplay_join_udp(np, address)) {
				message(np, bust_text("net.bad_address"), address);
				return;
			}
			go(np, BUST_NP_JOIN);
		}
		return;
	case ACT_FRIEND:
		np->friend_sel = r->index;
		go(np, BUST_NP_FRIEND);
		return;
	case ACT_ADD:
		go(np, BUST_NP_ADD);
		return;
	case ACT_MY_CODE:
		go(np, BUST_NP_MY_CODE);
		return;
	case ACT_REQUESTS:
		np->back_to = BUST_NP_MENU;
		go(np, BUST_NP_REQUEST);
		return;
	case ACT_INVITE:
		if (np->friend_sel < np->friend_count) {
			int const k = bust_presence_find(&np->pr, np->friends[np->friend_sel].pub);
			if (bust_presence_invite(&np->pr, k)) {
				go(np, BUST_NP_INVITING);
			}
		}
		return;
	case ACT_REMOVE:
		if (np->friend_sel < np->friend_count) {
			bust_presence_remove(&np->pr, bust_presence_find(&np->pr, np->friends[np->friend_sel].pub));
			memmove(&np->friends[np->friend_sel], &np->friends[np->friend_sel + 1],
				sizeof(np->friends[0]) * (size_t)(np->friend_count - np->friend_sel - 1));
			np->friend_count--;
			friends_save(np);
		}
		go(np, BUST_NP_MENU);
		return;
	case ACT_ENTER_FRIEND:
		np->entering_friend = true;
		np->entering_code = false;
		np->place = (int)strlen(np->fcode);
		np->gx = np->gy = 0;
		go(np, BUST_NP_ENTER);
		return;
	case ACT_PASTE_FRIEND: {
		char *const clip = bust_platform_clipboard_text();
		u8 pub[32];
		char code[BUST_FRIEND_CODE + 1];
		if (clip && bust_friend_link_parse(clip, pub)) {
			bust_presence_ask_key(&np->pr, pub);
		} else if (clip && bust_friend_code_parse(clip, code)) {
			bust_presence_ask_code(&np->pr, code);
		} else {
			message(np, bust_text("net.bad_code"), NULL);
		}
		free(clip);
		cursor_fix(np);
		return;
	}
	case ACT_ADD_RECENT:
		/* a key met in an encrypted session (its check code shown on both screens): a friend here at once; the other device
		 * is asked too, so it need not add this one back by hand */
		if (r->index < np->recents.count) {
			bust_net_recent const *const e = &np->recents.e[r->index];
			if (bust_presence_add(&np->pr, e->key, e->name) >= 0) {
				friend_keep(np, e->key, e->name);
				bust_presence_ask_key(&np->pr, e->key);
				bust_log("net: %s is a friend now", e->name);
			}
			cursor_fix(np);
		}
		return;
	case ACT_SHOW_QR:
		go(np, BUST_NP_QR);
		return;
	case ACT_COPY_LINK: {
		char link[BUST_FRIEND_LINK];
		bust_friend_link(np->identity.pub, link);
		bust_platform_clipboard_set(link);
		bust_log("net: the friend link copied");
		return;
	}
	case ACT_ACCEPT: case ACT_REFUSE:
		if (np->screen == BUST_NP_REQUEST) {
			bust_presence_answer(&np->pr, 0, r->act == ACT_ACCEPT);
			go(np, np->pr.req_count ? BUST_NP_REQUEST : np->back_to);
		} else if (np->screen == BUST_NP_INVITED) {
			bust_presence_reply(&np->pr, r->act == ACT_ACCEPT);
			if (r->act == ACT_REFUSE) {
				go(np, np->back_to);
			}
		}
		return;
	case ACT_BACK:
		go(np, np->screen == BUST_NP_QR ? BUST_NP_MY_CODE
			: np->screen == BUST_NP_FRIEND || np->screen == BUST_NP_ADD || np->screen == BUST_NP_MY_CODE ? BUST_NP_MENU : np->back_to);
		return;
	case ACT_CANCEL: case ACT_OK:
		if (np->screen == BUST_NP_INVITING) {
			bust_presence_withdraw(&np->pr);
			go(np, BUST_NP_FRIEND);
			return;
		}
		stop_all(np);
		go(np, BUST_NP_MENU);
		return;
	default:
		return;
	}
}

bool bust_netplay_join_lan(bust_netplay *const np)
{
	bust_netplay_open(np);
	np_row const search = { .act = ACT_LAN_JOIN };
	act(np, &search);
	np->lan_first = np->lan_on;
	return np->lan_on;
}

/* ENTER: the address or the room's code typed. */
static char *edit_text(bust_netplay *const np) { return np->entering_friend ? np->fcode : np->entering_code ? np->code : np->edit; }
static int edit_max(bust_netplay const *const np)
{
	return np->entering_friend ? BUST_FRIEND_CODE + 2 : np->entering_code ? BUST_RZ_CODE : BUST_NP_EDIT;
}
/* A character the entry takes: a friend code's, a room code's, an address's. */
static bool edit_ok(bust_netplay const *const np, char const c)
{
	if (np->entering_friend) {
		return c == '-' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');   /* read loosely by bust_friend_code_parse */
	}
	if (np->entering_code) {
		return strchr(BUST_RZ_ALPHABET, c) != NULL;
	}
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == '.' || c == ':' || c == '-' || c == '_' || c == '[' || c == ']';
}

static bool edit_put(bust_netplay *const np, char const c)
{
	char *const t = edit_text(np);
	int const len = (int)strlen(t);
	if (len >= edit_max(np) || np->place > len) {
		return false;
	}
	memmove(t + np->place + 1, t + np->place, (size_t)(len - np->place + 1));
	t[np->place++] = c;
	return true;
}

static bool edit_back(bust_netplay *const np)
{
	char *const t = edit_text(np);
	int const len = (int)strlen(t);
	if (np->place <= 0 || len == 0) {
		return false;
	}
	memmove(t + np->place - 1, t + np->place, (size_t)(len - np->place + 1));
	np->place--;
	return true;
}

static void edit_done(bust_netplay *const np)
{
	if (np->entering_friend) {
		char code[BUST_FRIEND_CODE + 1];
		if (!np->fcode[0]) {
			go(np, BUST_NP_ADD);
			return;
		}
		if (!bust_friend_code_parse(np->fcode, code)) {
			message(np, bust_text("net.bad_code"), np->fcode);
			return;
		}
		if (!strcmp(code, np->pr.code) || !bust_presence_ask_code(&np->pr, code)) {
			message(np, bust_text("net.bad_code"), np->fcode);
			return;
		}
		np->fcode[0] = 0;
		go(np, BUST_NP_ADD);
		return;
	}
	if (np->entering_code) {
		if ((int)strlen(np->code) != BUST_RZ_CODE) {
			go(np, BUST_NP_MENU);
			return;
		}
		if (!bust_rz_start(&np->rz, np->server, BUST_RZ_JOIN, np->code, &np->hello)) {
			message(np, bust_text("net.cannot_join"), np->rz.error);
			bust_rz_stop(&np->rz);
			return;
		}
		np->rz_on = true;
		go(np, BUST_NP_JOIN);
		return;
	}
	if (!np->edit[0]) {
		go(np, BUST_NP_MENU);
		return;
	}
	if (!bust_netplay_join_udp(np, np->edit)) {
		message(np, bust_text("net.bad_address"), np->edit);
		return;
	}
	go(np, BUST_NP_JOIN);
}

static void edit_paste(bust_netplay *const np)
{
	char *const clip = bust_platform_clipboard_text();
	if (!clip) {
		return;
	}
	for (char const *p = clip; *p; p++) {
		char c = *p;
		if (c >= 'a' && c <= 'z') {
			c = (char)(c - 'a' + 'A');
		}
		if (c && edit_ok(np, c)) {
			edit_put(np, c);
		}
	}
	free(clip);
}

void bust_netplay_message(bust_netplay *const np, char const *const line0, char const *const line1) { message(np, line0, line1); }

bool bust_netplay_typing(bust_netplay const *const np) { return np->open && np->screen == BUST_NP_ENTER; }

bool bust_netplay_type(bust_netplay *const np, char const *const text, bool const backspace, bool const enter, bool const escape)
{
	if (!bust_netplay_typing(np)) {
		return false;
	}
	np->cue = 0;
	for (char const *p = text ? text : ""; *p; p++) {
		char c = *p;
		if (c >= 'a' && c <= 'z') {
			c = (char)(c - 'a' + 'A');
		}
		if (c && edit_ok(np, c)) {
			np->cue = edit_put(np, c) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();
		}
	}
	if (backspace) {
		np->cue = edit_back(np) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();
	}
	if (enter) {
		np->cue = BUST_FE_SEL_CUE_CONFIRM;
		edit_done(np);
	} else if (escape) {
		np->cue = bust_fe_leave_cue();
		go(np, np->entering_friend ? BUST_NP_ADD : BUST_NP_MENU);
	}
	return (text && *text) || backspace || enter || escape;
}

static bool input_enter(bust_netplay *const np, u32 const pressed)
{
	if (pressed & BUST_PAD_UP) {
		np->gy = (np->gy + GRID_ROWS) % (GRID_ROWS + 1);
	} else if (pressed & BUST_PAD_DOWN) {
		np->gy = (np->gy + 1) % (GRID_ROWS + 1);
	} else if (pressed & BUST_PAD_LEFT) {
		np->gx = np->gy == GRID_ROWS ? (np->gx + 2) % 3 : (np->gx + GRID_COLS - 1) % GRID_COLS;
	} else if (pressed & BUST_PAD_RIGHT) {
		np->gx = np->gy == GRID_ROWS ? (np->gx + 1) % 3 : (np->gx + 1) % GRID_COLS;
	} else if (pressed & BUST_PAD_L1) {
		np->place = np->place > 0 ? np->place - 1 : 0;
	} else if (pressed & BUST_PAD_R1) {
		np->place = np->place < (int)strlen(edit_text(np)) ? np->place + 1 : np->place;
	} else if (pressed & BUST_PAD_SQUARE) {
		np->cue = edit_back(np) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();
		return true;
	} else if (pressed & BUST_PAD_START) {
		np->cue = BUST_FE_SEL_CUE_CONFIRM;
		edit_done(np);
		return true;
	} else if (pressed & BUST_PAD_BACK) {
		np->cue = bust_fe_leave_cue();
		go(np, np->entering_friend ? BUST_NP_ADD : BUST_NP_MENU);
		return true;
	} else if (pressed & BUST_PAD_CROSS) {
		if (np->gy < GRID_ROWS) {
			char const c = grid[np->gy][np->gx];
			bool const ok = edit_ok(np, c);
			np->cue = ok && edit_put(np, c) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();
		} else if (np->gx == 0) {
			edit_paste(np);
			np->cue = BUST_FE_SEL_CUE_MOVE;
		} else if (np->gx == 1) {
			np->cue = edit_back(np) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();
		} else {
			np->cue = BUST_FE_SEL_CUE_CONFIRM;
			edit_done(np);
		}
		return true;
	} else {
		return false;
	}
	if (np->gy == GRID_ROWS && np->gx > 2) {
		np->gx = 2;
	}
	np->cue = BUST_FE_SEL_CUE_MOVE;
	return true;
}

bool bust_netplay_input(bust_netplay *const np, u32 const pressed)
{
	np->cue = 0;
	np->left = false;
	if (!np->open || !pressed) {
		return false;
	}
	if (np->screen == BUST_NP_ENTER) {
		return input_enter(np, pressed);
	}
	np_row rows[BUST_NP_ROWS];
	char title[64];
	int const n = build(np, rows, title, sizeof(title));
	if (pressed & (BUST_PAD_UP | BUST_PAD_DOWN)) {
		int const step = (pressed & BUST_PAD_UP) ? n - 1 : 1;
		for (int i = 1; i <= n; i++) {
			int const k = (np->cursor + step * i) % n;
			if (selectable(&rows[k])) {
				if (k != np->cursor) {
					np->cue = BUST_FE_SEL_CUE_MOVE;
				}
				np->cursor = k;
				break;
			}
		}
		return true;
	}
	if (pressed & BUST_PAD_BACK) {
		np->cue = bust_fe_leave_cue();
		if (np->screen == BUST_NP_MENU) {
			bust_netplay_close(np);
			np->left = true;
		} else if (np->screen == BUST_NP_FRIEND || np->screen == BUST_NP_ADD || np->screen == BUST_NP_MY_CODE || np->screen == BUST_NP_QR) {
			go(np, np->screen == BUST_NP_QR ? BUST_NP_MY_CODE : BUST_NP_MENU);
		} else if (np->screen == BUST_NP_REQUEST || np->screen == BUST_NP_INVITED || np->screen == BUST_NP_INVITING) {
			np_row r;
			memset(&r, 0, sizeof(r));
			r.act = np->screen == BUST_NP_INVITING ? ACT_CANCEL : np->screen == BUST_NP_REQUEST && !np->pr.req_count ? ACT_BACK : ACT_REFUSE;
			act(np, &r);
		} else {
			stop_all(np);
			go(np, BUST_NP_MENU);
		}
		return true;
	}
	if ((pressed & (BUST_PAD_CROSS | BUST_PAD_START)) && np->cursor < n && selectable(&rows[np->cursor])) {
		np->cue = BUST_FE_SEL_CUE_CONFIRM;
		act(np, &rows[np->cursor]);
		return true;
	}
	return false;
}

void bust_netplay_host_again(bust_netplay *const np, bust_np_way const way)
{
	np_row r;
	memset(&r, 0, sizeof(r));
	r.act = way == BUST_NP_BLUETOOTH ? ACT_BT_HOST : way == BUST_NP_LAN ? ACT_LAN_HOST : ACT_NET_HOST;
	act(np, &r);
}

bool bust_netplay_point(bust_netplay *const np, int const row)
{
	if (!np->open || row < 0) {
		return false;
	}
	if (np->screen == BUST_NP_ENTER) {   /* bust_fe_draw_name_entry's hits: the cells, the three buttons, the field */
		int const cells = GRID_ROWS * GRID_COLS;
		if (row < cells) {
			np->gy = row / GRID_COLS;
			np->gx = row % GRID_COLS;
			return true;
		}
		if (row < cells + 3) {
			np->gy = GRID_ROWS;
			np->gx = row - cells;
			return true;
		}
		return false;
	}
	np_row rows[BUST_NP_ROWS];
	char title[64];
	int const n = build(np, rows, title, sizeof(title));
	if (row >= n || !selectable(&rows[row])) {
		return false;
	}
	if (np->cursor != row) {
		np->cue = BUST_FE_SEL_CUE_MOVE;
		np->cursor = row;
	}
	return true;
}

int bust_netplay_rows(bust_netplay const *const np, char out[][64], int const max, int *const cursor, char *const title, int const title_size)
{
	np_row rows[BUST_NP_ROWS];
	int const n = build(np, rows, title, title_size);
	int k = 0;
	for (int i = 0; i < n && k < max; i++, k++) {
		snprintf(out[k], 64, "%.40s%s%.20s", rows[i].label, rows[i].value[0] ? " " : "", rows[i].value);
	}
	*cursor = np->cursor;
	return k;
}

/* QR CODE's page: the friend link as a QR code (another phone's camera opens it), in the band under the list: dark modules on a light
 * square with the standard quiet zone of 4 modules, each module the most whole pixels the band allows. */
static void draw_qr(bust_netplay const *const np, bust_renderer *const r)
{
	static u8 qr[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
	static u8 for_key[32];
	static bool made;
	if (!made || memcmp(for_key, np->identity.pub, 32) != 0) {
		char link[BUST_FRIEND_LINK];
		bust_friend_link(np->identity.pub, link);
		static u8 temp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
		made = qrcodegen_encodeText(link, temp, qr, qrcodegen_Ecc_LOW, 1, 6, qrcodegen_Mask_AUTO, true);
		memcpy(for_key, np->identity.pub, 32);
		if (!made) {
			return;
		}
	}
	int y0, y1;
	if (!bust_fe_list_room(&y0, &y1)) {
		return;
	}
	int const size = qrcodegen_getSize(qr), whole = size + 8;
	int const room = y1 - y0 - 4;
	int const unit = room / whole;
	if (unit < 1) {
		return;
	}
	int const side = whole * unit, x = (bust_gfx_width(r) - side) / 2, y = y0 + 2 + (room - side) / 2;
	bust_gfx_tile(r, x, y, side, side, 0xffffffu, 0, BUST_BLEND_OPAQUE);
	for (int my = 0; my < size; my++) {
		for (int mx = 0; mx < size; mx++) {
			if (qrcodegen_getModule(qr, mx, my)) {
				bust_gfx_tile(r, x + (mx + 4) * unit, y + (my + 4) * unit, unit, unit, 0x000000u, 0, BUST_BLEND_OPAQUE);
			}
		}
	}
	bust_ui_add(BUST_UI_MARK, "qr", -1, x, y, x + side, y + side, 0, 0, NULL);
}

bool bust_netplay_draw_art(bust_netplay *const np, bust_renderer *const r, bust_fe_art const *const art, u32 const ticks)
{
	if (!np->open) {
		return false;
	}
	if (np->screen == BUST_NP_ENTER) {
		static char const *const buttons[3] = { "net.paste", "net.delete", "net.connect" };
		char const *bt[3] = { bust_text(buttons[0]), bust_text(buttons[1]), bust_text(buttons[2]) };
		if (np->entering_friend) {
			bt[2] = bust_text("net.ok");
			return bust_fe_draw_name_entry(art, r, ticks, bust_text("net.enter_friend"), np->fcode, BUST_FRIEND_CODE + 2, np->place, grid,
				GRID_ROWS, GRID_COLS, bt, np->gx, np->gy);
		}
		if (np->entering_code) {
			return bust_fe_draw_name_entry(art, r, ticks, bust_text("net.enter_code"), np->code, BUST_RZ_CODE, np->place, grid, GRID_ROWS,
				GRID_COLS, bt, np->gx, np->gy);
		}
		int const from = np->place >= ENTRY_PLACES ? np->place - ENTRY_PLACES + 1 : 0;
		return bust_fe_draw_name_entry(art, r, ticks, bust_text("net.enter_address"), np->edit + from, ENTRY_PLACES, np->place - from,
			grid, GRID_ROWS, GRID_COLS, bt, np->gx, np->gy);
	}
	np_row rows[BUST_NP_ROWS];
	char title[64];
	int const n = build(np, rows, title, sizeof(title));
	bust_fe_list_row list[BUST_NP_ROWS];
	static bust_fe_widget const line = { .kind = BUST_FE_WIDGET_LINE };
	for (int i = 0; i < n; i++) {
		list[i] = (bust_fe_list_row){ rows[i].label, rows[i].value[0] ? rows[i].value : NULL, rows[i].enabled, rows[i].heading, false,
			rows[i].line ? &line : NULL, false };
	}
	bool const drawn = bust_fe_draw_list(art, r, ticks, title, list, n, np->cursor);
	if (drawn && np->screen == BUST_NP_QR && np->identity_on) {
		draw_qr(np, r);
	}
	return drawn;
}

bool bust_netplay_live(bust_netplay const *const np) { return np->session_on && bust_session_open(&np->session); }

bool bust_netplay_closed(bust_netplay *const np)
{
	if (!np->session_on || np->session.state != BUST_SESSION_CLOSED || np->closed_seen) {
		return false;
	}
	np->closed_seen = true;
	return true;
}

int bust_netplay_controller(bust_netplay const *const np) { return bust_netplay_live(np) && np->session.controller ? np->ctrl : 0; }

bool bust_netplay_watching(bust_netplay const *const np) { return np->watch && bust_netplay_live(np); }

void bust_netplay_watch_screen(bust_netplay *const np)
{
	np->open = true;
	go(np, BUST_NP_WATCHING);
}

void bust_netplay_watchers_round(bust_netplay *const np, bust_msg_round const *const setup, u64 const start_at)
{
	for (int i = 0; i < BUST_NP_WATCHERS; i++) {
		if (np->watcher_on[i] && bust_session_open(&np->watcher[i]) && np->watcher_round[i] != setup->round) {
			np->watcher_round[i] = setup->round;
			bust_session_watch_round(&np->watcher[i], setup, start_at, BUST_NP_WATCH_DELAY_US);
		}
	}
}

void bust_netplay_watchers_item(bust_netplay *const np, bust_net_watch const *const w)
{
	for (int i = 0; i < BUST_NP_WATCHERS; i++) {
		if (np->watcher_on[i] && np->watcher_round[i]) {
			bust_session_watch_item(&np->watcher[i], w);
		}
	}
}

void bust_netplay_watchers_progress(bust_netplay *const np, u32 const tick)
{
	if (np->now - np->progress_at < 250000u) {
		return;
	}
	np->progress_at = np->now;
	for (int i = 0; i < BUST_NP_WATCHERS; i++) {
		if (np->watcher_on[i] && np->watcher_round[i]) {
			bust_session_watch_progress(&np->watcher[i], tick);
		}
	}
}

int bust_netplay_watchers(bust_netplay const *const np)
{
	int n = 0;
	for (int i = 0; i < BUST_NP_WATCHERS; i++) {
		n += np->watcher_on[i] && bust_session_open(&np->watcher[i]);
	}
	return n;
}

char const *bust_netplay_peer(bust_netplay const *const np)
{
	return np->session_on && np->session.hello_got && np->session.theirs.name[0] ? np->session.theirs.name : "?";
}

/* A session that ended before the select (a refusal, a host that gave up): the screen says why. */
static void session_ended(bust_netplay *const np)
{
	char why[96];
	snprintf(why, sizeof(why), "%s", np->session.why_text);
	stop_all(np);
	message(np, bust_text("net.stopped"), why);
}

/* The player allowed Bluetooth while a row waited on it: the row goes on (its search or its hosting), or a controller's wait
 * or search adds Bluetooth to the local network's. */
static void bt_permitted(bust_netplay *const np)
{
	char why[96] = "";
	if (np->bt_retry && np->open && np->screen == BUST_NP_MESSAGE) {
		np_row r;
		memset(&r, 0, sizeof(r));
		r.act = (np_act)np->bt_retry;
		np->bt_retry = 0;
		bust_log("net: Bluetooth allowed: going on");
		act(np, &r);
		return;
	}
	np->bt_retry = 0;
	if (np->bt_ctrl_wait && !np->session_on && np->ctrl == 1 && !np->bt_hosting) {
		np->bt_hosting = bust_bt_host_start(np->hello.name, why, sizeof(why));
	} else if (np->bt_ctrl_wait && !np->session_on && np->ctrl == 2 && !np->bt_scanning && bust_bt_scan_start(why, sizeof(why))) {
		np->bt_scanning = true;
		np->bt_count = 0;
		np->bt_listed_at = np->now;
	}
	np->bt_ctrl_wait = false;
}

/* The presence's events: a request or an invitation shown when the player is on a calm page (else kept, or declined as busy),
 * a friend added, an answer, an accepted invitation's link. */
static bool calm(bust_netplay const *const np)
{
	return np->open && (np->screen == BUST_NP_MENU || np->screen == BUST_NP_FRIEND || np->screen == BUST_NP_ADD || np->screen == BUST_NP_MY_CODE
		|| np->screen == BUST_NP_QR);
}

static void presence_events(bust_netplay *const np)
{
	bust_pr_event e;
	while (bust_presence_event(&np->pr, &e)) {
		char const *const who = e.friend >= 0 && e.friend < np->pr.count && np->pr.f[e.friend].name[0] ? np->pr.f[e.friend].name : "?";
		switch (e.kind) {
		case BUST_PR_EV_REQUEST:
			if (calm(np)) {
				np->back_to = np->screen;
				go(np, BUST_NP_REQUEST);
			} else {
				cursor_fix(np);
			}
			break;
		case BUST_PR_EV_ADDED:
			if (e.friend >= 0) {
				friend_keep(np, np->pr.f[e.friend].pub, np->pr.f[e.friend].name);
				bust_log("net: %s is a friend now", who);
				if (np->open && np->screen == BUST_NP_ADD) {
					message(np, who, bust_text("net.now_friends"));
				}
			}
			cursor_fix(np);
			break;
		case BUST_PR_EV_UNANSWERED:
			if (np->open && np->screen == BUST_NP_ADD) {
				message(np, bust_text("net.no_answer"), bust_text("net.no_answer_info"));
			}
			break;
		case BUST_PR_EV_INVITED:
			if (calm(np)) {
				np->back_to = np->screen;
				go(np, BUST_NP_INVITED);
			} else {
				bust_presence_reply(&np->pr, false);   /* busy elsewhere on the screen */
			}
			break;
		case BUST_PR_EV_DECLINED:
			if (np->open && np->screen == BUST_NP_INVITING) {
				message(np, who, bust_text("net.declined"));
			}
			break;
		case BUST_PR_EV_WITHDRAWN:
			if (np->open && np->screen == BUST_NP_INVITED) {
				go(np, np->back_to);
			}
			break;
		case BUST_PR_EV_LINK: {
			int side = 0;
			bust_link *const l = bust_presence_take_link(&np->pr, &side);
			if (l && !np->session_on) {
				stop_all(np);
				np->way = BUST_NP_INTERNET;
				begin_session(np, l, side);
				bust_log("net: %s with %s", side == 0 ? "hosting" : "joining", who);
				if (np->open) {
					go(np, BUST_NP_JOIN);
				}
			} else {
				bust_link_free(l);
			}
			break;
		}
		}
	}
}

/* The test's answers (bust_netplay_friend_test): every request and invitation taken, or a friend there invited. */
static void friend_test_pass(bust_netplay *const np)
{
	bust_presence *const pr = &np->pr;
	if (np->friend_test == BUST_NP_ACCEPTS) {
		if (bust_presence_requests(pr) > 0) {
			bust_presence_answer(pr, 0, true);
		} else if (pr->invited >= 0) {
			bust_presence_reply(pr, true);
		}
	}
	for (int i = 0; i < pr->count && np->friend_test == BUST_NP_INVITES; i++) {
		if (bust_presence_invite(pr, i)) {   /* refused while an invitation is out */
			bust_log("net: inviting %s", pr->f[i].name);
		}
	}
}

static void presence_pump(bust_netplay *const np, u64 const now_us)
{
	if (!np->open || np->session_on) {
		presence_stop(np);
		return;
	}
	presence_start(np);
	if (!np->pr.on) {
		return;
	}
	if (!np->pr_boot && SDL_GetAtomicInt(&boot_state) == 2) {
		np->pr_boot = true;
		for (int i = 0; i < BOOT_NAMES; i++) {
			if (boot_ok[i]) {
				bust_dht_add_boot(&np->pr.dht, &boot_addr[i]);
			}
		}
	}
	take_link(np);
	portmap_pump(np);
	np->pr.hold = !np->pm_taken && !np->pm_told && now_us - np->pr_started < PORTMAP_WAIT_US;
	bool was[BUST_FRIENDS];
	for (int i = 0; i < np->pr.count; i++) {
		was[i] = bust_presence_online(&np->pr, i);
	}
	bust_presence_pump(&np->pr, now_us, (u64)time(NULL));
	bool changed = false;
	for (int i = 0; i < np->pr.count; i++) {
		changed |= was[i] != bust_presence_online(&np->pr, i);
	}
	if (changed && np->open && (np->screen == BUST_NP_MENU || np->screen == BUST_NP_FRIEND)) {
		cursor_fix(np);
	}
	if (np->friend_test == BUST_NP_ACCEPTS) {   /* before the screen answers for a player who is not on its lists */
		friend_test_pass(np);
	}
	presence_events(np);
	if (np->friend_test == BUST_NP_INVITES && np->pr.on && !np->session_on) {   /* after: an answer just in starts the session */
		friend_test_pass(np);
	}
}

void bust_netplay_pump(bust_netplay *const np, u64 const now_us)
{
	np->now = now_us;
	presence_pump(np, now_us);
	hear_network(np);
	if ((np->bt_retry || np->bt_ctrl_wait) && now_us - np->bt_perm_at > BT_LIST_EVERY_US) {
		np->bt_perm_at = now_us;
		if (bust_bt_permitted()) {
			bt_permitted(np);
		}
	}
	if (np->open && np->screen == BUST_NP_MENU && (!np->bt_state_at || now_us - np->bt_state_at > BT_STATE_EVERY_US)) {
		np->bt_state_at = now_us;
		bust_bt_state const was = np->bt_state;
		np->bt_state = bust_bt_state_now();
		bool const radio_was = np->radio_on;
		np->radio_on = bust_net_radio_on();
		if (was != np->bt_state || radio_was != np->radio_on) {
			cursor_fix(np);
		}
	}
	if (np->lan_on) {
		bust_discover_pump(&np->lan, now_us);
		if (np->lan.changed) {
			np->lan.changed = false;
			cursor_fix(np);
		}
		if (np->lan_first && np->lan.count > 0) {
			np->lan_first = false;
			bust_log("net: found %s", np->lan.host[0].name);
			np_row const first = { .act = ACT_PICK };
			act(np, &first);
		}
	}
	if (np->bt_scanning && np->open && np->screen == BUST_NP_FIND && now_us - np->bt_listed_at > BT_LIST_EVERY_US) {
		int const was = np->bt_count;
		np->bt_count = bust_bt_nearby(np->bt, BUST_BT_DEVICES);
		np->bt_listed_at = now_us;
		if (was != np->bt_count) {
			cursor_fix(np);
		}
	}
	if (np->rz_on && !np->session_on) {
		bust_rz_pump(&np->rz, now_us);
		if (np->rz.state == BUST_RZ_PAIRED) {
			int const side = np->rz.side;
			bust_link *const l = bust_rz_link(&np->rz);
			np->rz_on = false;
			if (l) {
				begin_session(np, l, side);
				if (np->open && np->screen == BUST_NP_WAIT) {
					go(np, BUST_NP_JOIN);   /* the punch and the handshake */
				}
			} else {
				message(np, bust_text("net.cannot_join"), NULL);
			}
		} else if (np->rz.state == BUST_RZ_FAILED) {
			char why[96];
			snprintf(why, sizeof(why), "%s", np->rz.error);
			bust_rz_stop(&np->rz);
			np->rz_on = false;
			message(np, bust_text("net.stopped"), why);
		} else if (np->open && np->screen == BUST_NP_WAIT) {
			cursor_fix(np);   /* the code came */
		}
	}
	if (np->bt_hosting && (!np->session_on || np->session.state == BUST_SESSION_LINKING)) {
		bust_link *const l = bust_bt_host_accept();
		if (l) {
			bust_bt_host_stop();
			np->bt_hosting = false;
			if (np->session_on) {   /* the local network's host still waiting (a controller's): Bluetooth came first */
				bust_session_free(&np->session);
				np->session_on = false;
			}
			np->way = BUST_NP_BLUETOOTH;
			begin_session(np, l, 0);
		}
	} else if (np->bt_hosting && np->session_on && np->session.state != BUST_SESSION_LINKING) {
		bust_bt_host_stop();   /* the local network's guest came first */
		np->bt_hosting = false;
	}

	if (np->bt_joining && !np->session_on) {
		bool done = false;
		char why[96] = "";
		bust_link *const l = bust_bt_connect(&np->bt_target, &done, why, sizeof(why));
		if (done) {
			np->bt_joining = false;
			if (l) {
				begin_session(np, l, 1);
			} else {
				message(np, bust_text("net.cannot_join"), why);
			}
		}
	}
	if (np->session_on) {
		bust_session_pump(&np->session, now_us);
		if (!np->met && bust_session_open(&np->session)) {
			meet(np);
		}
		if (bust_session_relinking(&np->session) && np->way == BUST_NP_BLUETOOTH) {
			relink_bt(np);
		} else if (np->bt_relinking) {
			relink_stop(np);
		}
		watchers_pump(np, now_us);
		if (np->open && bust_session_open(&np->session) && np->watch && np->screen != BUST_NP_WATCHING) {
			go(np, BUST_NP_WATCHING);   /* a spectator: its screen until a round comes */
			if (np->lan_on) {
				bust_discover_stop(&np->lan);
				np->lan_on = false;
			}
		}
		if (np->open && bust_session_open(&np->session) && !np->watch) {
			np->open = false;   /* past the handshake: the select is the app's */
			if (np->lan_on) {
				bust_discover_stop(&np->lan);
				np->lan_on = false;
			}
		}
		if (np->open && np->session.state == BUST_SESSION_CLOSED) {
			session_ended(np);
		}
	}
}

/* The select in lockstep. */

void bust_netplay_select_begin(bust_netplay *const np, bust_records const *const mine)
{
	np->records = *mine;
	if (np->session.hello_got) {
		np->records.clear_a |= np->session.theirs.records[0];
		np->records.clear_b |= np->session.theirs.records[1];
		np->records.unlock5 |= np->session.theirs.records[2];
		np->records.unlock3 |= np->session.theirs.records[3];
	}
	np->select_on = true;
	np->fe_gen = (u16)np->session.round;
	np->fe_next = 0;
	np->fe_mine = 0;
	np->fe_theirs = 0;
	np->fe_carry = 0;
	np->fe_carry_point = np->fe_carry_stage = 0;
	memset(np->fe_point, 0, sizeof(np->fe_point));
	memset(np->fe_stage, 0, sizeof(np->fe_stage));
	memset(np->fe_pressed, 0, sizeof(np->fe_pressed));
	memset(np->fe_held, 0, sizeof(np->fe_held));
	np->round_wait = false;
	np->end_sent = false;
	/* this side's delay: a one-way trip (half the round trip) and as much again for its jitter, in the select's ticks (about
	 * 20 ms), and two more; its first ticks go out empty, so each side keeps its own */
	u32 const rtt = bust_session_rtt_now(&np->session);
	u32 delay = rtt / 20000u + 2u;
	delay = delay < BUST_NP_FE_DELAY ? BUST_NP_FE_DELAY : delay > BUST_NP_FE_DELAY_MAX ? BUST_NP_FE_DELAY_MAX : delay;
	np->fe_delay = delay;
	for (u32 t = 0; t < delay; t++) {
		bust_session_fe const e = { t, 0, 0, 0, 0, np->fe_gen };
		bust_session_fe_out(&np->session, &e);
		np->fe_mine++;
	}
	bust_log("net: the select's input delay %u ticks (round trip %u ms)", (unsigned)delay, (unsigned)(rtt / 1000u));
}

void bust_netplay_select_local(bust_netplay *const np, u16 const pressed, u16 const held, u8 const point, u8 const stage)
{
	if (!np->select_on || !np->session_on) {
		return;
	}
	int const me = np->session.side;
	np->fe_carry |= pressed;
	if (point) {
		np->fe_carry_point = point;
	}
	if (stage) {
		np->fe_carry_stage = stage;
	}
	if (np->fe_mine - np->fe_next >= np->fe_delay + BUST_NP_FE_SLACK) {
		return;   /* the other side's clock runs slower: this side waits rather than run ever further ahead; the input waits too */
	}
	int const k = (int)(np->fe_mine % BUST_NP_FE_RING);
	bust_session_fe const e = { np->fe_mine, np->fe_carry, held, np->fe_carry_point, np->fe_carry_stage, np->fe_gen };
	np->fe_pressed[me][k] = e.pressed;
	np->fe_held[me][k] = e.held;
	np->fe_point[me][k] = e.point;
	np->fe_stage[me][k] = e.stage;
	bust_session_fe_out(&np->session, &e);
	np->fe_carry = 0;
	np->fe_carry_point = np->fe_carry_stage = 0;
	np->fe_mine++;
}

bool bust_netplay_select_next(bust_netplay *const np, bust_session_fe out[2])
{
	if (!np->select_on || !np->session_on) {
		return false;
	}
	int const me = np->session.side, other = me ^ 1;
	bust_session_fe e;
	while (bust_session_fe_in(&np->session, &e)) {
		if (e.gen != np->fe_gen || e.tick != np->fe_theirs) {
			continue;   /* another select's (one that ended behind this side's: its last ticks), or a repeat */
		}
		np->fe_pressed[other][e.tick % BUST_NP_FE_RING] = e.pressed;
		np->fe_held[other][e.tick % BUST_NP_FE_RING] = e.held;
		np->fe_point[other][e.tick % BUST_NP_FE_RING] = e.point;
		np->fe_stage[other][e.tick % BUST_NP_FE_RING] = e.stage;
		np->fe_theirs++;
	}
	if (np->fe_next >= np->fe_mine || np->fe_next >= np->fe_theirs) {
		return false;
	}
	int const k = (int)(np->fe_next % BUST_NP_FE_RING);
	for (int p = 0; p < 2; p++) {
		out[p] = (bust_session_fe){ np->fe_next, np->fe_pressed[p][k], np->fe_held[p][k], np->fe_point[p][k], np->fe_stage[p][k], np->fe_gen };
	}
	np->fe_next++;
	return true;
}

int bust_netplay_select_budget(bust_netplay const *const np, int const elapsed)
{
	int const behind = (int)(np->fe_mine - np->fe_next) - (int)np->fe_delay;   /* the select's ticks later than this side's schedule */
	int const more = behind > 1 ? behind - 1 : 0;
	return elapsed + (more < elapsed ? more : elapsed);
}

void bust_netplay_select_end(bust_netplay *const np) { np->select_on = false; }
