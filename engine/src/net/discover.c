/* discover.c — finding hosts on the local network. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE   /* glibc: the interfaces' flags (IFF_BROADCAST) beside strict POSIX */
#endif
#include "discover.h"

#include <stdio.h>
#include <string.h>

#include "udp_link.h"

/* getifaddrs: every POSIX system the engine runs on, Android from API 24 (the APK starts at 21: the probes there go to the
 * limited broadcast and the loopback alone, the address shown is the default route's); none where the links have no
 * sockets */
#if !defined(_WIN32) && !BUST_NET_NONE && (!defined(__ANDROID__) || __ANDROID_API__ >= 24)
#define HAVE_IFADDRS 1
#include <ifaddrs.h>
#include <net/if.h>
#endif

#define PROBE_EVERY_US 1000000u
#define FORGET_US      4000000u

enum { BEACON_LEN = 2 + 1 + 1 + 2 + BUST_NET_NAME + BUST_NET_VERSION };

int bust_beacon_write(u8 *const out, int const cap, u8 const edition, u8 const flags, u16 const port, char const *const name,
	char const *const version)
{
	if (cap < BEACON_LEN) {
		return 0;
	}
	memset(out, 0, BEACON_LEN);
	wr16(out, BUST_NET_PROTO);
	out[2] = edition;
	out[3] = flags;   /* BUST_BEACON_*: a guest already, a controller's host, a round to watch */
	wr16(out + 4, port);
	if (name) {
		memcpy(out + 6, name, strnlen(name, BUST_NET_NAME - 1));
	}
	if (version) {
		memcpy(out + 6 + BUST_NET_NAME, version, strnlen(version, BUST_NET_VERSION - 1));
	}
	return BEACON_LEN;
}

bool bust_beacon_read(u8 const *const in, int const len, bust_found_host *const out)
{
	if (len < BEACON_LEN) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	out->proto = rd16(in);
	out->edition = in[2];
	out->busy = (in[3] & BUST_BEACON_BUSY) != 0;
	out->controller = (in[3] & BUST_BEACON_CONTROLLER) != 0;
	out->watchable = (in[3] & BUST_BEACON_WATCHABLE) != 0;
	bust_addr_set_port(&out->addr, rd16(in + 4));
	memcpy(out->name, in + 6, BUST_NET_NAME - 1);
	memcpy(out->version, in + 6 + BUST_NET_NAME, BUST_NET_VERSION - 1);
	return true;
}

bool bust_discover_start(bust_discover *const d, u16 const port)
{
	memset(d, 0, sizeof(*d));
	d->port = port;
	d->sock = bust_sock_udp(AF_INET, 0);
	if (d->sock == BUST_SOCK_NONE) {
		return false;
	}
	bust_sock_broadcast(d->sock);
	bust_group_open(&d->group);
	return true;
}

bust_sock bust_discover_take(bust_discover *const d)
{
	bust_sock const s = d->sock;
	bust_group_close(&d->group);
	d->sock = BUST_SOCK_NONE;
	d->count = 0;
	return s;
}

void bust_discover_stop(bust_discover *const d) { bust_sock_close(bust_discover_take(d)); }

static void probe_to(bust_discover *const d, bust_addr const *const to)
{
	u8 p[12] = { 'O', 'G', 'N', 1, BUST_UDP_PROBE, 0, 0, 0, 0, 0, 0, 0 };
	bust_sock_sendto(d->sock, p, sizeof(p), to);
}

/* The probe to the limited broadcast and to each interface's own broadcast (a router may not pass the first between its
 * networks; some systems send the first on one interface only). */
static void probe(bust_discover *const d)
{
	bust_addr a;
	bust_addr_broadcast(d->port, &a);
	probe_to(d, &a);
	bust_addr_loopback(d->port, &a);
	probe_to(d, &a);   /* a host on this machine (two copies of the game, the tests) */
	u8 p[12] = { 'O', 'G', 'N', 1, BUST_UDP_PROBE };
	wr32(p + 8, d->port);   /* by the group every host hears it: the port's own answers */
	bust_group_send(d->sock, p, sizeof(p));
#if HAVE_IFADDRS
	struct ifaddrs *list = NULL;
	if (getifaddrs(&list) != 0) {
		return;
	}
	for (struct ifaddrs const *i = list; i; i = i->ifa_next) {
		if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_BROADCAST) || !i->ifa_broadaddr) {
			continue;
		}
		memset(&a, 0, sizeof(a));
		memcpy(&a.sa, i->ifa_broadaddr, sizeof(struct sockaddr_in));
		a.len = sizeof(struct sockaddr_in);
		bust_addr_set_port(&a, d->port);
		probe_to(d, &a);
	}
	freeifaddrs(list);
#endif
}

/* A host's beacon, sent from `from`: into the list, or seen again. */
static void take(bust_discover *const d, u8 const *const buf, int const n, bust_addr const *const from, u64 const now_us)
{
	bust_found_host h;
	if (n < 12 || buf[0] != 'O' || buf[1] != 'G' || buf[2] != 'N' || buf[3] != 1 || buf[4] != BUST_UDP_BEACON
		|| !bust_beacon_read(buf + 12, n - 12, &h)) {
		return;
	}
	u16 const port = bust_addr_port(&h.addr);
	h.addr = *from;
	bust_addr_set_port(&h.addr, port);
	h.seen_us = now_us;
	int i = 0;
	while (i < d->count && !bust_addr_equal(&d->host[i].addr, &h.addr)) {
		i++;
	}
	if (i == d->count) {
		if (d->count >= BUST_DISCOVER_MAX) {
			return;
		}
		d->count++;
		d->changed = true;
	} else if (d->host[i].busy != h.busy || strcmp(d->host[i].name, h.name) != 0) {
		d->changed = true;
	}
	d->host[i] = h;
}

void bust_discover_pump(bust_discover *const d, u64 const now_us)
{
	if (d->sock == BUST_SOCK_NONE) {
		return;
	}
	if (!d->last_probe_us || now_us - d->last_probe_us >= PROBE_EVERY_US) {
		d->last_probe_us = now_us;
		probe(d);
	}
	u8 buf[256];
	bust_addr from;
	int n;
	while ((n = bust_sock_recvfrom(d->sock, buf, sizeof(buf), &from)) > 0) {
		take(d, buf, n, &from, now_us);
	}
	while ((n = bust_group_recv(&d->group, buf, sizeof(buf), &from, now_us)) > 0) {
		take(d, buf, n, &from, now_us);
	}
	for (int i = 0; i < d->count;) {
		if (now_us - d->host[i].seen_us > FORGET_US) {
			d->host[i] = d->host[--d->count];
			d->changed = true;
		} else {
			i++;
		}
	}
}

#if !BUST_NET_ADHOC
/* The address a socket aimed at a private network's far end would send from: the default route's interface (no datagram
 * goes out: a UDP connect only picks the route). */
static int route_address(char out[][48], int const max)
{
	if (max <= 0 || !bust_sock_init()) {
		return 0;
	}
	bust_sock const s = bust_sock_udp(AF_INET, 0);
	if (s == BUST_SOCK_NONE) {
		return 0;
	}
	bust_addr aim;
	bust_addr_loopback(9, &aim);
	((struct sockaddr_in *)&aim.sa)->sin_addr.s_addr = htonl(0x0afffffeu);   /* 10.255.255.254 */
	bust_addr me;
	socklen_t len = sizeof(me.sa);
	int n = 0;
	if (connect(s, (struct sockaddr const *)&aim.sa, (socklen_t)aim.len) == 0 && getsockname(s, (struct sockaddr *)&me.sa, &len) == 0) {
		me.len = (u32)len;
		char t[64];
		bust_addr_text(&me, t, sizeof(t));
		char *const colon = strrchr(t, ':');
		if (colon) {
			*colon = 0;
		}
		if (strcmp(t, "0.0.0.0") != 0 && strncmp(t, "127.", 4) != 0) {
			snprintf(out[n++], 48, "%.47s", t);
		}
	}
	bust_sock_close(s);
	return n;
}
#endif

int bust_net_local_addresses(char out[][48], int const max)
{
	int n = 0;
#if BUST_NET_ADHOC
	(void)out; (void)max;   /* none that a player types */
#elif HAVE_IFADDRS
	struct ifaddrs *list = NULL;
	if (getifaddrs(&list) != 0) {
		return route_address(out, max);
	}
	for (struct ifaddrs const *i = list; i && n < max; i = i->ifa_next) {
		if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP)) {
			continue;
		}
		bust_addr a;
		memset(&a, 0, sizeof(a));
		memcpy(&a.sa, i->ifa_addr, sizeof(struct sockaddr_in));
		a.len = sizeof(struct sockaddr_in);
		char t[64];
		bust_addr_text(&a, t, sizeof(t));
		char *const colon = strrchr(t, ':');
		if (colon) {
			*colon = 0;
		}
		snprintf(out[n++], 48, "%.47s", t);
	}
	freeifaddrs(list);
#else
	n = route_address(out, max);
#endif
	return n;
}

#if !BUST_NET_ADHOC
bool bust_net_radio_on(void) { return true; }
#endif
#if !defined(__ANDROID__) && !BUST_NET_ADHOC
void bust_net_wifi_awake(bool const on) { (void)on; }
void bust_net_multicast(bool const on) { (void)on; }   /* Android's are net/bt_android.c's (the Java side holds the lock) */
#endif
