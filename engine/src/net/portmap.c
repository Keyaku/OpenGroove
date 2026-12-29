/* portmap.c — asking the router to forward a UDP port to this device: PCP, NAT-PMP, UPnP. */
#include "portmap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crypto.h"
/* BUST_NO_UPNP (util/machine.h): a build without miniupnpc, for a system whose library lacks what it needs: PCP and
 * NAT-PMP alone */
#ifndef BUST_NO_UPNP
#include "miniupnpc.h"
#include "upnpcommands.h"
#include "upnperrors.h"
#endif

#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <sys/select.h>
#include <sys/time.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include <net/route.h>
#include <sys/sysctl.h>
#endif
#endif
#endif

enum {
	SEARCH_MS = 2000,          /* UPnP: the search's wait */
	STRAIGHT_MS = 1000,        /* UPnP: the gateway's own answer's */
	TRIES = 2, FIRST_MS = 250, /* PCP, NAT-PMP: the datagram sent again, each wait twice the last */
	GATEWAY_PORT = 5351,
	PCP_LEN = 60, PMP_LEN = 12, PMP_ANSWER = 16,
	PROTO_UDP = 17
};

/* Both protocols' fields are in network order. */
static void wb16(u8 *const p, u16 const v)
{
	p[0] = (u8)(v >> 8);
	p[1] = (u8)v;
}
static void wb32(u8 *const p, u32 const v)
{
	wb16(p, (u16)(v >> 16));
	wb16(p + 2, (u16)v);
}
static u16 rb16(u8 const *const p) { return (u16)(p[0] << 8 | p[1]); }

/* A datagram's wait: true when one came within `ms`. */
static bool wait_ms(bust_sock const s, int const ms)
{
	fd_set r;
	FD_ZERO(&r);
	FD_SET(s, &r);
	struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
	return select((int)s + 1, &r, NULL, NULL, &tv) > 0;
}

/* `out` sent to the gateway until an answer comes from it (`in`'s bytes; 0 none). */
static int exchange(bust_sock const s, bust_addr const *const gw, u8 const *const out, int const len, u8 *const in, int const cap)
{
	for (int t = 0, ms = FIRST_MS; t < TRIES; t++, ms *= 2) {
		bust_sock_sendto(s, out, len, gw);
		while (wait_ms(s, ms)) {
			bust_addr from;
			int const n = bust_sock_recvfrom(s, in, cap, &from);
			if (n > 0 && bust_addr_equal(&from, gw)) {
				return n;
			}
			if (n <= 0) {
				break;   /* nothing listens there */
			}
		}
	}
	return 0;
}

/* This device's address towards the gateway, in network order (0 unknown): PCP's requests carry it. */
static u32 own_address(bust_addr const *const gw)
{
	bust_sock const s = bust_sock_udp(AF_INET, 0);
	if (s == BUST_SOCK_NONE) {
		return 0;
	}
	struct sockaddr_in me;
	socklen_t len = sizeof(me);
	memset(&me, 0, sizeof(me));
	u32 ip = 0;
	if (connect(s, (struct sockaddr const *)&gw->sa, (socklen_t)gw->len) == 0 && getsockname(s, (struct sockaddr *)&me, &len) == 0) {
		ip = me.sin_addr.s_addr;
	}
	bust_sock_close(s);
	return ip;
}

static void dotted(u8 const ip[4], char *const out, size_t const size)
{
	if (ip[0] | ip[1] | ip[2] | ip[3]) {
		snprintf(out, size, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
	} else {
		out[0] = 0;
	}
}

/* An IPv4 address as PCP writes every address: IPv4-mapped IPv6. */
static void mapped(u8 out[16], u8 const ip[4])
{
	memset(out, 0, 10);
	out[10] = out[11] = 0xff;
	memcpy(out + 12, ip, 4);
}

static int pcp_request(bust_portmap const *const pm, u32 const own, u32 const lease, u8 q[PCP_LEN])
{
	memset(q, 0, PCP_LEN);
	q[0] = 2;
	q[1] = 1;   /* MAP */
	wb32(q + 4, lease);
	mapped(q + 8, (u8 const *)&own);
	memcpy(q + 24, pm->nonce, sizeof(pm->nonce));
	q[36] = PROTO_UDP;
	wb16(q + 40, pm->port);
	wb16(q + 42, pm->ext ? pm->ext : pm->port);
	u8 const any[4] = { 0, 0, 0, 0 };
	mapped(q + 44, any);
	return PCP_LEN;
}

static int pmp_request(bust_portmap const *const pm, u32 const lease, u8 q[PMP_LEN])
{
	memset(q, 0, PMP_LEN);
	q[1] = 1;   /* UDP */
	wb16(q + 4, pm->port);
	wb16(q + 6, lease ? pm->ext ? pm->ext : pm->port : 0);
	wb32(q + 8, lease);
	return PMP_LEN;
}

bool bust_portmap_ask(bust_portmap *const pm, bust_addr const *const gateway, u16 const port, int const lease_s, char *const why, size_t const why_size)
{
	if (pm->port != port) {   /* not a renewal */
		memset(pm, 0, sizeof(*pm));
		pm->port = port;
		bust_net_random(pm->nonce, sizeof(pm->nonce));
	}
	pm->way = BUST_PORTMAP_NONE;
	bust_sock const s = bust_sock_udp(AF_INET, 0);
	if (s == BUST_SOCK_NONE) {
		snprintf(why, why_size, "no socket");
		return false;
	}
	snprintf(why, why_size, "the router answers neither PCP nor NAT-PMP");
	u32 const own = own_address(gateway);
	u8 q[PCP_LEN], a[1100];
	int n = exchange(s, gateway, q, pcp_request(pm, own, (u32)lease_s, q), a, sizeof(a));
	if (n >= PCP_LEN && a[0] == 2 && a[1] == 0x81 && a[3] == 0 && !memcmp(a + 24, pm->nonce, sizeof(pm->nonce)) && a[36] == PROTO_UDP
		&& rb16(a + 40) == port && rb16(a + 42)) {
		pm->way = BUST_PORTMAP_PCP;
		pm->ext = rb16(a + 42);
		dotted(a + 56, pm->wan, sizeof(pm->wan));
	} else if (n >= 4 && a[0] == 2 && a[3] > 1) {   /* it speaks PCP (1 is "another version") and refuses */
		snprintf(why, why_size, "the router refused port %u (PCP: %u)", (unsigned)port, (unsigned)a[3]);
	} else {
		n = exchange(s, gateway, q, pmp_request(pm, (u32)lease_s, q), a, sizeof(a));
		if (n >= PMP_ANSWER && a[0] == 0 && a[1] == 129 && rb16(a + 2) == 0 && rb16(a + 8) == port && rb16(a + 10)) {
			pm->way = BUST_PORTMAP_NATPMP;
			pm->ext = rb16(a + 10);
			u8 const ask[2] = { 0, 0 };   /* its public address */
			n = exchange(s, gateway, ask, sizeof(ask), a, sizeof(a));
			if (n >= 12 && a[0] == 0 && a[1] == 128 && rb16(a + 2) == 0) {
				dotted(a + 8, pm->wan, sizeof(pm->wan));
			}
		} else if (n >= 4 && a[0] == 0 && rb16(a + 2)) {
			snprintf(why, why_size, "the router refused port %u (NAT-PMP: %u)", (unsigned)port, (unsigned)rb16(a + 2));
		}
	}
	bust_sock_close(s);
	if (pm->way == BUST_PORTMAP_NONE) {
		return false;
	}
	pm->gateway = *gateway;
	dotted((u8 const *)&own, pm->lan, sizeof(pm->lan));
	return true;
}

#ifndef BUST_NO_UPNP
/* The gateway asked straight for its UPnP description (SSDP's unicast search): its address, false when it does not answer. */
static bool upnp_straight(char const *const gateway, char *const url, size_t const size)
{
	static char const ask[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
		"ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
	bust_addr to;
	bust_sock const s = bust_addr_parse(gateway, 1900, &to) ? bust_sock_udp(AF_INET, 0) : BUST_SOCK_NONE;
	if (s == BUST_SOCK_NONE) {
		return false;
	}
	bool found = false;
	bust_sock_sendto(s, ask, sizeof(ask) - 1, &to);
	while (!found && wait_ms(s, STRAIGHT_MS)) {
		char text[1500];
		bust_addr from;
		int const n = bust_sock_recvfrom(s, text, sizeof(text) - 1, &from);
		if (n <= 0) {
			break;
		}
		text[n] = 0;
		for (char const *p = strstr(text, "\r\n"); p && !found; p = strstr(p + 2, "\r\n")) {   /* LOCATION, in any case */
			static char const name[] = "location:";
			size_t i = 0;
			while (i < sizeof(name) - 1 && p[2 + i] && (p[2 + i] | 0x20) == (name[i] | 0x20)) {
				i++;
			}
			if (i == sizeof(name) - 1) {
				p += 2 + i;
				p += strspn(p, " \t");
				size_t const len = strcspn(p, "\r\n");
				/* the gateway's own description only, whoever wrote the answer */
				size_t const gl = strlen(gateway);
				found = len < size && !strncmp(p, "http://", 7) && !strncmp(p + 7, gateway, gl) && (p[7 + gl] == ':' || p[7 + gl] == '/');
				if (found) {
					memcpy(url, p, len);
					url[len] = 0;
				}
				p -= 2;
			}
		}
	}
	bust_sock_close(s);
	return found;
}

static bool upnp(bust_portmap *const pm, char const *const gateway, u16 const port, int const lease_s, char *const why, size_t const why_size)
{
	struct UPNPUrls urls;
	struct IGDdatas data;
	memset(&urls, 0, sizeof(urls));
	memset(&data, 0, sizeof(data));
	char url[256];
	bool known = gateway[0] && upnp_straight(gateway, url, sizeof(url)) && UPNP_GetIGDFromUrl(url, &urls, &data, pm->lan, sizeof(pm->lan)) == 1;
	if (known && !data.first.servicetype[0]) {
		FreeUPNPUrls(&urls);
		known = false;
	}
	if (known) {
		UPNP_GetExternalIPAddress(urls.controlURL, data.first.servicetype, pm->wan);
	} else {
		int error = 0;
		struct UPNPDev *const devs = upnpDiscover(SEARCH_MS, NULL, NULL, 0, 0, 2, &error);
		if (!devs) {
			snprintf(why, why_size, "no router answered (PCP, NAT-PMP, UPnP)");
			return false;
		}
		int const igd = UPNP_GetValidIGD(devs, &urls, &data, pm->lan, sizeof(pm->lan), pm->wan, sizeof(pm->wan));
		freeUPNPDevlist(devs);
		if (igd != UPNP_CONNECTED_IGD && igd != UPNP_PRIVATEIP_IGD) {
			snprintf(why, why_size, "no router that forwards ports (UPnP: %d)", igd);
			if (igd) {
				FreeUPNPUrls(&urls);
			}
			return false;
		}
	}
	char ext[8], lease[16];
	snprintf(ext, sizeof(ext), "%u", (unsigned)port);
	snprintf(lease, sizeof(lease), "%d", lease_s);
	int const r = UPNP_AddPortMapping(urls.controlURL, data.first.servicetype, ext, ext, pm->lan, "OpenGroove", "UDP", NULL, lease);
	if (r == UPNPCOMMAND_SUCCESS) {
		snprintf(pm->control, sizeof(pm->control), "%s", urls.controlURL ? urls.controlURL : "");
		snprintf(pm->service, sizeof(pm->service), "%s", data.first.servicetype);
		pm->port = pm->ext = port;
		pm->way = BUST_PORTMAP_UPNP;
	} else {
		snprintf(why, why_size, "the router refused port %u (UPnP %d: %s)", (unsigned)port, r, strupnperror(r) ? strupnperror(r) : "?");
	}
	FreeUPNPUrls(&urls);
	return r == UPNPCOMMAND_SUCCESS;
}
#endif

bool bust_portmap_add(bust_portmap *const pm, u16 const port, int const lease_s, char *const why, size_t const why_size)
{
	char gateway[48] = "";
	bust_addr gw;
#ifdef BUST_NO_UPNP
	snprintf(why, why_size, "no router answered (PCP, NAT-PMP)");   /* unless the ask below says more */
#endif
	char const *const only = getenv("BUST_PORTMAP");   /* "upnp" (tests): a router that speaks all three answers the first alone */
	if (bust_net_gateway(gateway, sizeof(gateway)) && bust_addr_parse(gateway, GATEWAY_PORT, &gw) && !(only && !strcmp(only, "upnp"))
		&& bust_portmap_ask(pm, &gw, port, lease_s, why, why_size)) {
		return true;
	}
#ifndef BUST_NO_UPNP
	return upnp(pm, gateway, port, lease_s, why, why_size);
#else
	return false;
#endif
}

void bust_portmap_remove(bust_portmap *const pm)
{
#ifndef BUST_NO_UPNP
	if (pm->way == BUST_PORTMAP_UPNP) {
		char ext[8];
		snprintf(ext, sizeof(ext), "%u", (unsigned)pm->ext);
		UPNP_DeletePortMapping(pm->control, pm->service, ext, "UDP", NULL);
		memset(pm, 0, sizeof(*pm));
		return;
	}
#endif
	if (pm->way != BUST_PORTMAP_NONE) {
		bust_sock const s = bust_sock_udp(AF_INET, 0);
		if (s != BUST_SOCK_NONE) {
			u8 q[PCP_LEN], a[1100];
			int const len = pm->way == BUST_PORTMAP_PCP ? pcp_request(pm, own_address(&pm->gateway), 0, q) : pmp_request(pm, 0, q);
			exchange(s, &pm->gateway, q, len, a, sizeof(a));
			bust_sock_close(s);
		}
	}
	memset(pm, 0, sizeof(*pm));
}

#if defined(__ANDROID__)
/* net/bt_android.c's: the route table is closed to apps, the system's connectivity service says */
#elif defined(_WIN32)
bool bust_net_gateway(char *const out, int const cap)
{
	MIB_IPFORWARDROW row;
	out[0] = 0;
	if (GetBestRoute(0x08080808u, 0, &row) != NO_ERROR || !row.dwForwardNextHop) {   /* the way to any public address */
		return false;
	}
	u32 const ip = row.dwForwardNextHop;
	dotted((u8 const *)&ip, out, (size_t)cap);
	return out[0] != 0;
}
#elif defined(__linux__)
bool bust_net_gateway(char *const out, int const cap)
{
	out[0] = 0;
	FILE *const f = fopen("/proc/net/route", "r");
	char line[256];
	unsigned long best = 0;
	while (f && fgets(line, sizeof(line), f)) {
		char name[64];
		unsigned long dest, gw, flags, metric;
		/* interface, destination, gateway (both as the number in memory), flags, references, use, metric */
		if (sscanf(line, "%63s %lx %lx %lx %*s %*s %lu", name, &dest, &gw, &flags, &metric) == 5 && !dest && (flags & 2)
			&& (!out[0] || metric < best)) {
			u32 const ip = (u32)gw;
			dotted((u8 const *)&ip, out, (size_t)cap);
			best = metric;
		}
	}
	if (f) {
		fclose(f);
	}
	return out[0] != 0;
}
#elif defined(__APPLE__) && TARGET_OS_OSX
bool bust_net_gateway(char *const out, int const cap)
{
	out[0] = 0;
	int mib[6] = { CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY };
	size_t len = 0;
	if (sysctl(mib, 6, NULL, &len, NULL, 0) != 0 || !len) {
		return false;
	}
	char *const buf = malloc(len);
	if (buf && sysctl(mib, 6, buf, &len, NULL, 0) == 0) {
		for (char const *p = buf; p + sizeof(struct rt_msghdr) < buf + len && !out[0];) {
			struct rt_msghdr h;
			memcpy(&h, p, sizeof(h));
			if (!h.rtm_msglen) {
				break;
			}
			struct sockaddr_in to, gw;
			char const *const a = p + sizeof(h);   /* the destination, then the gateway, each padded to 4 bytes */
			memcpy(&to, a, sizeof(to));
			size_t const step = to.sin_len ? (to.sin_len + 3u) & ~3u : 4u;
			if ((h.rtm_addrs & (RTA_DST | RTA_GATEWAY)) == (RTA_DST | RTA_GATEWAY) && to.sin_addr.s_addr == 0) {
				memcpy(&gw, a + step, sizeof(gw));
				if (gw.sin_family == AF_INET) {
					dotted((u8 const *)&gw.sin_addr, out, (size_t)cap);
				}
			}
			p += h.rtm_msglen;
		}
	}
	free(buf);
	return out[0] != 0;
}
#else
bool bust_net_gateway(char *const out, int const cap)
{
	(void)cap;
	out[0] = 0;
	return false;
}
#endif
