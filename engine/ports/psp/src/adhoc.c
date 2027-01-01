/* adhoc.c — the sockets of the netplay links (src/net/sock.h) over the PSP's ad hoc radio, from console to console with no
 * router between them (util/machine.h BUST_NET_ADHOC). .claude/docs/engine/PSP.md "Ad hoc play".
 *
 * A datagram of the links is one of the system's (PDP: to a console's radio address and a port, or to every console of
 * the group); there are no streams, and no addresses to type. The radio is the worker thread's alone, since loading its
 * modules, looking for the other console and turning it off each take a second or more: a socket opened before the
 * consoles are in one group is a slot whose datagrams are lost, as on any network that is not up, and it gets its
 * system's socket at the first use after. The radio is on while a socket is open, or the links say they listen or play.
 *
 * The console that hosts makes the group; one that looks for a game only ever joins one it finds, and leaves it when it
 * made it itself (it hosted before) or is alone in it. Two that both made one would be two groups of one name, which
 * never hear each other. */
#include "net/sock.h"

#include <stdio.h>
#include <string.h>

#include <pspnet.h>
#include <pspnet_adhoc.h>
#include <pspnet_adhocctl.h>
#include <pspsysmem.h>
#include <pspthreadman.h>
#include <psputility_netmodules.h>
#include <pspwlan.h>

#include <SDL3/SDL.h>

#include "net/discover.h"

enum {
	MAC = 6,
	SOCKETS = 4,
	RECEIVED = 8 * 1024,              /* a socket's datagrams the system holds until they are read */
	FIRST_FREE_PORT = 40000,
	POOL = 128 * 1024,                /* the system's network memory, and its threads' priority and stack */
	NET_PRIORITY = 31,                /* above the main thread's 32: the scheduler shares no time between two of one priority */
	NET_STACK = 4 * 1024,
	CTL_STACK = 8 * 1024,
	GROUPS = 16,                      /* groups read of a search */
	STEP_US = 50 * 1000,
	ANSWER_US = 15 * 1000 * 1000,     /* a search's or a connection's longest */
	ALONE_US = 8 * 1000 * 1000        /* alone in a group this long: its host has gone */
};

/* the group's states (sceNetAdhocctlGetState) and the events its handler is told */
enum { GROUP_OFF = 0, GROUP_ON = 1 };
enum { EVENT_ERROR = 0, EVENT_SCANNED = 3 };

static char const GROUP[8] = "OGROOVE";

/* An address, in bust_addr's bytes. */
typedef struct {
	u16 family;
	u16 port;
	u8 mac[MAC];
} radio_addr;

typedef struct {
	bool open;
	u16 port;
	int id;                            /* the system's socket; 0: none yet */
	int group;                         /* g_group when it was made: of another, it is gone with that one */
} radio_sock;

static radio_sock g_sock[SOCKETS];
static u16 g_next_port = FIRST_FREE_PORT;
static bool g_listen, g_play;          /* bust_net_multicast's and bust_net_wifi_awake's */
static u8 g_mac[8];

/* between the main thread and the worker */
static SDL_Thread *g_worker;
static SDL_Semaphore *g_wake;
static SDL_AtomicInt g_want;           /* the radio is wanted */
static SDL_AtomicInt g_host;           /* this console makes the group */
static SDL_AtomicInt g_on;             /* in a group */
static SDL_AtomicInt g_group;          /* counts the groups entered */
static SDL_AtomicInt g_event;          /* the last event of the group's handler + 1; 0: none since the last request */
static SDL_AtomicInt g_error;          /* an error event's code */

/* Runs on a thread of the system's, whose stack is small: it only notes what it is told. */
static void group_event(int const event, int const error, void *const user)
{
	(void)user;
	SDL_SetAtomicInt(&g_error, error);
	SDL_SetAtomicInt(&g_event, event + 1);
}

static int group_state(void)
{
	int s = GROUP_OFF;
	return sceNetAdhocctlGetState(&s) < 0 ? GROUP_OFF : s;
}

/* Waits until the group's handler is told something, `event` or an error; true for `event`. */
static bool group_answer(int const event)
{
	for (int us = 0; us < ANSWER_US && SDL_GetAtomicInt(&g_want); us += STEP_US) {
		int const e = SDL_GetAtomicInt(&g_event);
		if (e == EVENT_ERROR + 1) {
			bust_log("net: ad hoc: error %08x", (unsigned)SDL_GetAtomicInt(&g_error));
		}
		if (e) {
			return e == event + 1;
		}
		sceKernelDelayThread(STEP_US);
	}
	return false;
}

/* Another console's group of the game's name; false when the search found none. */
static bool group_find(SceNetAdhocctlScanInfo *const out)
{
	SDL_SetAtomicInt(&g_event, 0);
	if (sceNetAdhocctlScan() < 0 || !group_answer(EVENT_SCANNED)) {
		return false;
	}
	static SceNetAdhocctlScanInfo found[GROUPS];
	int bytes = 0;
	if (sceNetAdhocctlGetScanInfo(&bytes, NULL) < 0 || bytes <= 0) {
		return false;
	}
	if (bytes > (int)sizeof found) {
		bytes = (int)sizeof found;
	}
	memset(found, 0, sizeof found);
	if (sceNetAdhocctlGetScanInfo(&bytes, found) < 0) {
		return false;
	}
	for (int i = 0; i < bytes / (int)sizeof found[0]; i++) {
		if (!memcmp(found[i].name, GROUP, sizeof GROUP)) {
			*out = found[i];
			return true;
		}
	}
	return false;
}

static void group_leave(void)
{
	sceNetAdhocctlDisconnect();
	for (int us = 0; us < ANSWER_US / 5 && group_state() != GROUP_OFF; us += STEP_US) {
		sceKernelDelayThread(STEP_US);
	}
}

static bool g_made;                    /* the group was entered as its host (the worker's) */

/* One try at being in the group: the host's own, or the one a search finds. */
static void group_enter(void)
{
	static SceNetAdhocctlScanInfo info;   /* read by the system until the group is joined */
	bool const host = SDL_GetAtomicInt(&g_host) != 0;
	if (!host && !group_find(&info)) {
		sceKernelDelayThread(4 * STEP_US);   /* never a loop without a sleep: this thread has the main one's priority */
		return;
	}
	g_made = host;
	SDL_SetAtomicInt(&g_event, 0);
	int const rc = host ? sceNetAdhocctlConnect(GROUP) : sceNetAdhocctlJoin(&info);
	if (rc < 0) {
		bust_log("net: ad hoc: no group (%08x)", (unsigned)rc);
		sceKernelDelayThread(10 * STEP_US);
		return;
	}
	for (int us = 0; us < ANSWER_US && SDL_GetAtomicInt(&g_want) && group_state() != GROUP_ON; us += STEP_US) {
		if (SDL_GetAtomicInt(&g_event) == EVENT_ERROR + 1) {
			bust_log("net: ad hoc: no group: error %08x", (unsigned)SDL_GetAtomicInt(&g_error));
			break;
		}
		sceKernelDelayThread(STEP_US);
	}
	if (group_state() != GROUP_ON) {
		group_leave();   /* the try is given up, so that the next one starts from no group */
		sceKernelDelayThread(4 * STEP_US);
	}
}

/* No other console in the group. */
static bool group_alone(void)
{
	int bytes = 0;
	return sceNetAdhocctlGetPeerList(&bytes, NULL) < 0 || bytes <= 0;
}

/* The system's network taken down, from the step it got to. */
static void radio_down(int const step)
{
	if (step > 3) {
		group_leave();
		sceNetAdhocctlTerm();
	}
	if (step > 2) {
		sceNetAdhocTerm();
	}
	if (step > 1) {
		sceNetTerm();
	}
	if (step > 0) {
		sceUtilityUnloadNetModule(PSP_NET_MODULE_ADHOC);
		sceUtilityUnloadNetModule(PSP_NET_MODULE_COMMON);
	}
}

/* The system's network brought up; the step it got to, 4 all of it. */
static int radio_up(void)
{
	static struct productStruct product = { 0, { 'O', 'G', 'R', 'V', '0', '0', '0', '0', '1' }, { 0 } };
	unsigned const before = (unsigned)sceKernelTotalFreeMemSize();   /* outside the program's heap: the radio's modules, memory and threads go there */
	int const common = sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON), adhoc = sceUtilityLoadNetModule(PSP_NET_MODULE_ADHOC);
	int rc = sceNetInit(POOL, NET_PRIORITY, NET_STACK, NET_PRIORITY, NET_STACK);
	int step = 1;
	if (rc >= 0) {
		step = 2;
		rc = sceNetAdhocInit();
	}
	if (rc >= 0) {
		step = 3;
		rc = sceNetAdhocctlInit(CTL_STACK, NET_PRIORITY, &product);
	}
	if (rc >= 0) {
		step = 4;
		rc = sceNetAdhocctlAddHandler(group_event, NULL);
	}
	if (rc < 0) {
		bust_log("net: ad hoc: the radio did not start (step %d, %08x; modules %08x %08x)", step, (unsigned)rc, (unsigned)common, (unsigned)adhoc);
		radio_down(step);
		return 0;
	}
	sceWlanGetEtherAddr(g_mac);
	bust_log("net: ad hoc: the radio is on (%u KiB free outside the heap, %u before)", (unsigned)sceKernelTotalFreeMemSize() >> 10, before >> 10);
	return step;
}

static int radio_worker(void *const user)
{
	(void)user;
	for (;;) {
		if (!SDL_GetAtomicInt(&g_want)) {
			SDL_WaitSemaphore(g_wake);
			continue;
		}
		int const step = radio_up();
		if (!step) {
			sceKernelDelayThread(20 * STEP_US);
			continue;
		}
		int alone_us = 0;
		while (SDL_GetAtomicInt(&g_want)) {
			bool in = group_state() == GROUP_ON;
			if (in && !SDL_GetAtomicInt(&g_host)) {
				alone_us = group_alone() ? alone_us + STEP_US : 0;
				if (g_made || alone_us > ALONE_US) {
					SDL_SetAtomicInt(&g_on, 0);
					group_leave();
					alone_us = 0;
					in = false;
				}
			}
			if (in && !SDL_GetAtomicInt(&g_on)) {
				SDL_AddAtomicInt(&g_group, 1);
				bust_log("net: ad hoc: in the group");
			}
			SDL_SetAtomicInt(&g_on, in);
			if (in) {
				sceKernelDelayThread(STEP_US);
			} else {
				group_enter();   /* the first time, and again after the console slept or its switch went off */
			}
		}
		SDL_SetAtomicInt(&g_on, 0);
		radio_down(step);
		bust_log("net: ad hoc: the radio is off");
	}
	return 0;
}

/* The radio on while something uses it. */
static void radio_want(void)
{
	bool want = g_listen || g_play;
	for (int i = 0; i < SOCKETS; i++) {
		want = want || g_sock[i].open;
	}
	if (want && !g_worker) {
		g_wake = SDL_CreateSemaphore(0);
		g_worker = g_wake ? SDL_CreateThread(radio_worker, "ad hoc", NULL) : NULL;
	}
	if (SDL_SetAtomicInt(&g_want, want) != (int)want && want) {
		SDL_SignalSemaphore(g_wake);
	}
}

void bust_net_multicast(bool const on)
{
	g_listen = on;
	radio_want();
}

void bust_net_wifi_awake(bool const on)
{
	g_play = on;
	radio_want();
}

bool bust_net_radio_on(void) { return sceWlanGetSwitchState() != 0; }

/* The system's socket of an open slot; 0 while the consoles are in no group. */
static int socket_id(radio_sock *const s)
{
	if (!SDL_GetAtomicInt(&g_on)) {
		return 0;
	}
	int const group = SDL_GetAtomicInt(&g_group);
	if (s->id > 0 && s->group != group) {
		sceNetAdhocPdpDelete(s->id, 0);
		s->id = 0;
	}
	if (s->id <= 0) {
		s->id = sceNetAdhocPdpCreate(g_mac, s->port, RECEIVED, 0);
		static int told;
		if (s->id < 0 && s->id != told) {   /* tried again at every use: told once */
			told = s->id;
			bust_log("net: ad hoc: no socket on port %u (%08x)", (unsigned)s->port, (unsigned)s->id);
		}
		s->group = group;
	}
	return s->id > 0 ? s->id : 0;
}

static radio_sock *slot(bust_sock const s) { return s >= 0 && s < SOCKETS && g_sock[s].open ? &g_sock[s] : NULL; }

bool bust_sock_init(void) { return true; }

bust_sock bust_sock_udp(int const family, u16 const port)
{
	if (family != AF_INET || !bust_net_radio_on()) {
		return BUST_SOCK_NONE;
	}
	int at = BUST_SOCK_NONE;
	for (int i = SOCKETS - 1; i >= 0; i--) {
		if (g_sock[i].open && port && g_sock[i].port == port) {
			return BUST_SOCK_NONE;
		}
		if (!g_sock[i].open) {
			at = i;
		}
	}
	if (at < 0) {
		return BUST_SOCK_NONE;
	}
	if (!port) {
		g_next_port = g_next_port < FIRST_FREE_PORT + 999 ? (u16)(g_next_port + 1) : (u16)FIRST_FREE_PORT;
	}
	g_sock[at] = (radio_sock){ .open = true, .port = port ? port : g_next_port };
	SDL_SetAtomicInt(&g_host, port != 0);
	radio_want();
	return at;
}

void bust_sock_close(bust_sock const s)
{
	radio_sock *const r = slot(s);
	if (!r) {
		return;
	}
	if (r->id > 0) {   /* the radio is still up, in the group or not: this socket holds it */
		sceNetAdhocPdpDelete(r->id, 0);
	}
	*r = (radio_sock){ 0 };
	radio_want();
}

bool bust_sock_nonblocking(bust_sock const s) { return slot(s) != NULL; }
bool bust_sock_broadcast(bust_sock const s) { return slot(s) != NULL; }

u16 bust_sock_port(bust_sock const s)
{
	radio_sock const *const r = slot(s);
	return r ? r->port : 0;
}

static radio_addr addr_get(bust_addr const *const a)
{
	radio_addr r;
	memcpy(&r, &a->sa, sizeof r);
	return r;
}

static void addr_set(bust_addr *const a, u8 const *const mac, u16 const port)
{
	radio_addr r = { .family = AF_INET, .port = port };
	memcpy(r.mac, mac, MAC);
	memset(a, 0, sizeof *a);
	memcpy(&a->sa, &r, sizeof r);
	a->len = sizeof r;
}

int bust_sock_sendto(bust_sock const s, void const *const buf, int const len, bust_addr const *const to)
{
	radio_sock *const r = slot(s);
	if (!r || to->len != sizeof(radio_addr)) {
		return -1;
	}
	int const id = socket_id(r);
	radio_addr a = addr_get(to);
	static u8 const none[MAC];
	if (!id || !memcmp(a.mac, none, MAC)) {   /* no group yet, or this console itself */
		return len;
	}
	return sceNetAdhocPdpSend(id, a.mac, a.port, (void *)buf, (unsigned)len, 0, 1) < 0 ? 0 : len;   /* a full queue, a console out of reach: lost */
}

int bust_sock_recvfrom(bust_sock const s, void *const buf, int const cap, bust_addr *const from)
{
	radio_sock *const r = slot(s);
	if (!r) {
		return -1;
	}
	int const id = socket_id(r);
	if (!id) {
		return 0;
	}
	static u8 data[RECEIVED];   /* the system keeps a datagram longer than the room given for it, in front of the rest */
	u8 mac[8];
	u16 port = 0;
	int len = RECEIVED;
	if (sceNetAdhocPdpRecv(id, mac, &port, data, &len, 0, 1) < 0 || len <= 0) {
		return 0;
	}
	int const n = len < cap ? len : cap;
	memcpy(buf, data, (size_t)n);
	if (from) {
		addr_set(from, mac, port);
	}
	return n;
}

void bust_addr_broadcast(u16 const port, bust_addr *const out)
{
	static u8 const all[MAC] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	addr_set(out, all, port);
}

void bust_addr_loopback(u16 const port, bust_addr *const out)
{
	static u8 const none[MAC];
	addr_set(out, none, port);
}

bool bust_addr_equal(bust_addr const *const a, bust_addr const *const b)
{
	radio_addr const x = addr_get(a), y = addr_get(b);
	return a->len == b->len && x.port == y.port && !memcmp(x.mac, y.mac, MAC);
}

u16 bust_addr_port(bust_addr const *const a) { return addr_get(a).port; }

void bust_addr_set_port(bust_addr *const a, u16 const port)
{
	radio_addr const r = addr_get(a);
	addr_set(a, r.mac, port);
}

void bust_addr_text(bust_addr const *const a, char *const out, int const cap)
{
	radio_addr const r = addr_get(a);
	snprintf(out, (size_t)cap, "%02x-%02x-%02x-%02x-%02x-%02x:%u", r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5], (unsigned)r.port);
}

/* No address is typed, looked up or told to a third console. */
bool bust_addr_parse(char const *const text, u16 const port, bust_addr *const out)
{
	(void)text; (void)port;
	memset(out, 0, sizeof *out);
	return false;
}

int bust_addr_pack(bust_addr const *const a, u8 *const out)
{
	(void)a; (void)out;
	return 0;
}

int bust_addr_unpack(u8 const *const in, int const len, bust_addr *const out)
{
	(void)in; (void)len;
	memset(out, 0, sizeof *out);
	return 0;
}

/* The radio's streams are not used: nothing listens, nothing connects. */
bust_sock bust_sock_udp_shared(u16 const port)
{
	(void)port;
	return BUST_SOCK_NONE;
}

bust_sock bust_sock_listen(int const family, u16 const port)
{
	(void)family; (void)port;
	return BUST_SOCK_NONE;
}

bust_sock bust_sock_connect(bust_addr const *const to)
{
	(void)to;
	return BUST_SOCK_NONE;
}

int bust_sock_connected(bust_sock const s)
{
	(void)s;
	return -1;
}

bust_sock bust_sock_accept(bust_sock const listener, bust_addr *const from)
{
	(void)listener; (void)from;
	return BUST_SOCK_NONE;
}

int bust_sock_send(bust_sock const s, void const *const buf, int const len)
{
	(void)s; (void)buf; (void)len;
	return -1;
}

int bust_sock_recv(bust_sock const s, void *const buf, int const cap)
{
	(void)s; (void)buf; (void)cap;
	return -1;
}
