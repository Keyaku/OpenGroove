/* group.c — the local network's group: the game's small datagrams sent to every device on it. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE   /* glibc: struct ip_mreq and the interfaces' flags beside strict POSIX */
#endif
#include "group.h"

#include <stdio.h>
#include <string.h>

/* getifaddrs: as in discover.c; without it the system's default interface alone is used */
#if !defined(_WIN32) && !BUST_NET_NONE && (!defined(__ANDROID__) || __ANDROID_API__ >= 24)
#define HAVE_IFADDRS 1
#include <ifaddrs.h>
#include <net/if.h>
#endif

enum { PORT = 1900, NETS = 8, TEXT = 1024 };
#define GROUP_IP 0xeffffffau         /* 239.255.255.250 */
#define JOIN_EVERY_US 5000000u

static char const SEARCH[] = "M-SEARCH * HTTP/1.1\r\n";
static char const SERVICE[] = "\r\nST: urn:keyaku-github-io:service:opengroove:1\r\n";
static char const BYTES[] = "\r\nX-OPENGROOVE: ";

static bust_group_where where_on;

void bust_group_set_where(bust_group_where const where) { where_on = where; }

/* This device's addresses on the networks that take multicast, in network order: their count. */
static int nets(u32 out[NETS])
{
	if (where_on == BUST_GROUP_LOOPBACK) {
		out[0] = htonl(INADDR_LOOPBACK);
		return 1;
	}
	int n = 0;
#if HAVE_IFADDRS
	struct ifaddrs *list = NULL;
	if (getifaddrs(&list) == 0) {
		for (struct ifaddrs const *i = list; i && n < NETS; i = i->ifa_next) {
			unsigned const want = IFF_UP | IFF_MULTICAST;
			if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & want) == want && !(i->ifa_flags & IFF_LOOPBACK)) {
				struct sockaddr_in a;
				memcpy(&a, i->ifa_addr, sizeof(a));
				out[n++] = a.sin_addr.s_addr;
			}
		}
		freeifaddrs(list);
	}
#endif
	if (!n) {
		out[n++] = htonl(INADDR_ANY);   /* the system's choice */
	}
	return n;
}

/* Joined again every few seconds: an interface joined already answers with an error that changes nothing. */
static void join(bust_group *const g)
{
	u32 net[NETS];
	int const n = nets(net);
	for (int i = 0; i < n; i++) {
		struct ip_mreq m;
		memset(&m, 0, sizeof(m));
		m.imr_multiaddr.s_addr = htonl(GROUP_IP);
		m.imr_interface.s_addr = net[i];
		setsockopt(g->sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char const *)&m, sizeof(m));
	}
}

bool bust_group_open(bust_group *const g)
{
	memset(g, 0, sizeof(*g));
	g->sock = BUST_SOCK_NONE;
	if (where_on == BUST_GROUP_NOWHERE) {
		return false;
	}
	g->sock = bust_sock_udp_shared(PORT);
	g->on = g->sock != BUST_SOCK_NONE;
	return g->on;
}

void bust_group_close(bust_group *const g)
{
	if (g->on) {
		bust_sock_close(g->sock);
	}
	g->on = false;
	g->sock = BUST_SOCK_NONE;
}

static int hex(char const c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* The bytes of a search for the game's service; 0 for anything else on the group. */
static int parse(char const *const text, u8 *const buf, int const cap)
{
	if (strncmp(text, SEARCH, sizeof(SEARCH) - 1) != 0 || !strstr(text, SERVICE)) {
		return 0;
	}
	char const *p = strstr(text, BYTES);
	if (!p) {
		return 0;
	}
	p += sizeof(BYTES) - 1;
	int n = 0;
	for (; hex(p[0]) >= 0 && hex(p[1]) >= 0; p += 2) {
		if (n == cap) {
			return 0;
		}
		buf[n++] = (u8)(hex(p[0]) << 4 | hex(p[1]));
	}
	return *p == '\r' ? n : 0;
}

int bust_group_recv(bust_group *const g, u8 *const buf, int const cap, bust_addr *const from, u64 const now_us)
{
	if (!g->on) {
		return 0;
	}
	if (!g->joined || now_us - g->joined >= JOIN_EVERY_US) {
		g->joined = now_us ? now_us : 1;
		join(g);
	}
	char text[TEXT];
	for (int k = 0; k < 64; k++) {   /* other devices' searches and notices are skipped */
		int const n = bust_sock_recvfrom(g->sock, text, sizeof(text) - 1, from);
		if (n <= 0) {
			return 0;
		}
		text[n] = 0;
		int const got = parse(text, buf, cap);
		if (got) {
			return got;
		}
	}
	return 0;
}

void bust_group_send(bust_sock const s, u8 const *const buf, int const len)
{
	if (where_on == BUST_GROUP_NOWHERE || s == BUST_SOCK_NONE || len <= 0 || len > BUST_GROUP_MAX) {
		return;
	}
	char text[TEXT];
	int n = snprintf(text, sizeof(text), "%sHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1%s%s", SEARCH, SERVICE, BYTES + 2);
	for (int i = 0; i < len; i++) {
		n += snprintf(text + n, sizeof(text) - (size_t)n, "%02x", buf[i]);
	}
	n += snprintf(text + n, sizeof(text) - (size_t)n, "\r\n\r\n");
	bust_addr to;
	bust_addr_loopback(PORT, &to);
	((struct sockaddr_in *)&to.sa)->sin_addr.s_addr = htonl(GROUP_IP);
	u32 net[NETS];
	int const count = nets(net);
	for (int i = 0; i < count; i++) {
		struct in_addr a;
		a.s_addr = net[i];
		setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (char const *)&a, sizeof(a));
		bust_sock_sendto(s, text, n, &to);
	}
}
