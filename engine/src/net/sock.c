/* sock.c — the sockets the netplay links use, on POSIX and Winsock alike. */
#include "sock.h"

#if !BUST_NET_NONE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define SOCK_WOULD_BLOCK(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS || (e) == WSAEALREADY)
static int sock_err(void) { return WSAGetLastError(); }
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#define SOCK_WOULD_BLOCK(e) ((e) == EAGAIN || (e) == EWOULDBLOCK || (e) == EINPROGRESS || (e) == EALREADY)
static int sock_err(void) { return errno; }
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

bool bust_sock_init(void)
{
#ifdef _WIN32
	static bool done, ok;
	if (!done) {
		WSADATA w;
		ok = WSAStartup(MAKEWORD(2, 2), &w) == 0;
		done = true;
	}
	return ok;
#else
	return true;
#endif
}

bool bust_sock_nonblocking(bust_sock const s)
{
#ifdef _WIN32
	u_long on = 1;
	return ioctlsocket(s, FIONBIO, &on) == 0;
#else
	int const f = fcntl(s, F_GETFL, 0);
	return f >= 0 && fcntl(s, F_SETFL, f | O_NONBLOCK) == 0;
#endif
}

bool bust_sock_broadcast(bust_sock const s)
{
	int on = 1;
	return setsockopt(s, SOL_SOCKET, SO_BROADCAST, (char const *)&on, sizeof(on)) == 0;
}

void bust_sock_close(bust_sock const s)
{
	if (s == BUST_SOCK_NONE) {
		return;
	}
#ifdef _WIN32
	closesocket(s);
#else
	close(s);
#endif
}

static bust_sock sock_bound(int const family, int const type, u16 const port, bool const shared)
{
	if (!bust_sock_init()) {
		return BUST_SOCK_NONE;
	}
	bust_sock const s = socket(family, type, 0);
	if (s == BUST_SOCK_NONE) {
		bust_log("net: no %s socket (error %d)", family == AF_INET6 ? "IPv6" : "IPv4", sock_err());
		return BUST_SOCK_NONE;
	}
	int on = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char const *)&on, sizeof(on));
#ifdef __APPLE__
	if (shared) {   /* there a port is shared by this option, elsewhere by the first */
		setsockopt(s, SOL_SOCKET, SO_REUSEPORT, (char const *)&on, sizeof(on));
	}
#else
	(void)shared;
#endif
	struct sockaddr_storage ss;
	memset(&ss, 0, sizeof(ss));
	socklen_t len;
	if (family == AF_INET6) {
		int off = 0;
		setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (char const *)&off, sizeof(off));   /* IPv4 too, where the system allows */
		struct sockaddr_in6 *const a = (struct sockaddr_in6 *)&ss;
		a->sin6_family = AF_INET6;
		a->sin6_addr = in6addr_any;
		a->sin6_port = htons(port);
		len = sizeof(*a);
	} else {
		struct sockaddr_in *const a = (struct sockaddr_in *)&ss;
		a->sin_family = AF_INET;
		a->sin_addr.s_addr = htonl(INADDR_ANY);
		a->sin_port = htons(port);
		len = sizeof(*a);
	}
	if (bind(s, (struct sockaddr *)&ss, len) != 0 || !bust_sock_nonblocking(s)) {
		bust_log("net: the %s port %u is not to be had (error %d)", family == AF_INET6 ? "IPv6" : "IPv4", (unsigned)port, sock_err());
		bust_sock_close(s);
		return BUST_SOCK_NONE;
	}
	return s;
}

bust_sock bust_sock_udp(int const family, u16 const port) { return sock_bound(family, SOCK_DGRAM, port, false); }

bust_sock bust_sock_udp_shared(u16 const port) { return sock_bound(AF_INET, SOCK_DGRAM, port, true); }

bust_sock bust_sock_listen(int const family, u16 const port)
{
	bust_sock const s = sock_bound(family, SOCK_STREAM, port, false);
	if (s != BUST_SOCK_NONE && listen(s, 2) != 0) {
		bust_sock_close(s);
		return BUST_SOCK_NONE;
	}
	return s;
}

static void stream_options(bust_sock const s)
{
	int on = 1;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char const *)&on, sizeof(on));   /* small messages, sent at once */
#ifdef SO_NOSIGPIPE
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, (char const *)&on, sizeof(on));
#endif
}

bust_sock bust_sock_connect(bust_addr const *const to)
{
	if (!bust_sock_init()) {
		return BUST_SOCK_NONE;
	}
	bust_sock const s = socket(to->sa.ss_family, SOCK_STREAM, 0);
	if (s == BUST_SOCK_NONE) {
		return BUST_SOCK_NONE;
	}
	stream_options(s);
	if (!bust_sock_nonblocking(s)) {
		bust_sock_close(s);
		return BUST_SOCK_NONE;
	}
	if (connect(s, (struct sockaddr const *)&to->sa, (socklen_t)to->len) != 0 && !SOCK_WOULD_BLOCK(sock_err())) {
		bust_sock_close(s);
		return BUST_SOCK_NONE;
	}
	return s;
}

int bust_sock_connected(bust_sock const s)
{
	fd_set w, e;
	FD_ZERO(&w);
	FD_ZERO(&e);
	FD_SET(s, &w);
	FD_SET(s, &e);
	struct timeval tv = { 0, 0 };
	int const n = select((int)s + 1, NULL, &w, &e, &tv);
	if (n < 0) {
		return -1;
	}
	if (n == 0) {
		return 0;
	}
	int err = 0;
	socklen_t len = sizeof(err);
	if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &len) != 0 || err != 0 || FD_ISSET(s, &e)) {
		return -1;
	}
	return 1;
}

bust_sock bust_sock_accept(bust_sock const listener, bust_addr *const from)
{
	bust_addr a;
	socklen_t len = sizeof(a.sa);
	bust_sock const s = accept(listener, (struct sockaddr *)&a.sa, &len);
	if (s == BUST_SOCK_NONE) {
		return BUST_SOCK_NONE;
	}
	a.len = (u32)len;
	stream_options(s);
	if (!bust_sock_nonblocking(s)) {
		bust_sock_close(s);
		return BUST_SOCK_NONE;
	}
	if (from) {
		*from = a;
	}
	return s;
}

/* An IPv4 address as the IPv4-mapped IPv6 one (::ffff:a.b.c.d): what a dual-stack socket sends to. */
static void addr_mapped(bust_addr const *const a, bust_addr *const out)
{
	memset(out, 0, sizeof(*out));
	struct sockaddr_in const *const v4 = (struct sockaddr_in const *)&a->sa;
	struct sockaddr_in6 *const v6 = (struct sockaddr_in6 *)&out->sa;
	v6->sin6_family = AF_INET6;
	v6->sin6_port = v4->sin_port;
	v6->sin6_addr.s6_addr[10] = 0xff;
	v6->sin6_addr.s6_addr[11] = 0xff;
	memcpy(v6->sin6_addr.s6_addr + 12, &v4->sin_addr, 4);
	out->len = sizeof(*v6);
}

int bust_sock_sendto(bust_sock const s, void const *const buf, int const len, bust_addr const *const to)
{
	int n = (int)sendto(s, (char const *)buf, len, MSG_NOSIGNAL, (struct sockaddr const *)&to->sa, (socklen_t)to->len);
	if (n < 0 && !SOCK_WOULD_BLOCK(sock_err()) && to->sa.ss_family == AF_INET) {
		/* an IPv4 address on a dual-stack IPv6 socket: the system wants it mapped */
		bust_addr m;
		addr_mapped(to, &m);
		n = (int)sendto(s, (char const *)buf, len, MSG_NOSIGNAL, (struct sockaddr const *)&m.sa, (socklen_t)m.len);
	}
	if (n < 0) {
		return SOCK_WOULD_BLOCK(sock_err()) ? 0 : -1;
	}
	return n;
}

int bust_sock_recvfrom(bust_sock const s, void *const buf, int const cap, bust_addr *const from)
{
	bust_addr a;
	socklen_t len = sizeof(a.sa);
	int const n = (int)recvfrom(s, (char *)buf, cap, 0, (struct sockaddr *)&a.sa, &len);
	if (n < 0) {
		int const e = sock_err();
#ifdef _WIN32
		if (e == WSAECONNRESET || e == WSAEMSGSIZE) {   /* an ICMP unreachable for an earlier send, a datagram too long */
			return 0;
		}
#else
		if (e == ECONNREFUSED) {
			return 0;
		}
#endif
		return SOCK_WOULD_BLOCK(e) ? 0 : -1;
	}
	a.len = (u32)len;
	if (from) {
		*from = a;
	}
	return n;
}

int bust_sock_send(bust_sock const s, void const *const buf, int const len)
{
	int const n = (int)send(s, (char const *)buf, len, MSG_NOSIGNAL);
	if (n < 0) {
		return SOCK_WOULD_BLOCK(sock_err()) ? 0 : -1;
	}
	return n;
}

int bust_sock_recv(bust_sock const s, void *const buf, int const cap)
{
	int const n = (int)recv(s, (char *)buf, cap, 0);
	if (n == 0) {
		return -1;   /* the other end closed */
	}
	if (n < 0) {
		return SOCK_WOULD_BLOCK(sock_err()) ? 0 : -1;
	}
	return n;
}

u16 bust_sock_port(bust_sock const s)
{
	bust_addr a;
	socklen_t len = sizeof(a.sa);
	if (getsockname(s, (struct sockaddr *)&a.sa, &len) != 0) {
		return 0;
	}
	a.len = (u32)len;
	return bust_addr_port(&a);
}

bool bust_addr_parse(char const *const text, u16 const port, bust_addr *const out)
{
	if (!text || !*text || !bust_sock_init()) {
		return false;
	}
	char host[256];
	char const *port_text = NULL;
	if (text[0] == '[') {   /* [v6]:port */
		char const *const end = strchr(text, ']');
		if (!end || (size_t)(end - text - 1) >= sizeof(host)) {
			return false;
		}
		memcpy(host, text + 1, (size_t)(end - text - 1));
		host[end - text - 1] = 0;
		if (end[1] == ':') {
			port_text = end + 2;
		}
	} else {
		char const *const colon = strrchr(text, ':');
		bool const one_colon = colon && strchr(text, ':') == colon;   /* a bare IPv6 address has several */
		size_t const n = one_colon ? (size_t)(colon - text) : strlen(text);
		if (n >= sizeof(host)) {
			return false;
		}
		memcpy(host, text, n);
		host[n] = 0;
		if (one_colon) {
			port_text = colon + 1;
		}
	}
	char service[16];
	snprintf(service, sizeof(service), "%u", port_text && *port_text ? (unsigned)strtoul(port_text, NULL, 10) : (unsigned)port);
	struct addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;
	if (getaddrinfo(host, service, &hints, &res) != 0 || !res) {
		return false;
	}
	/* IPv4 first: a dual-stack socket reaches it, and most NATs are IPv4's */
	struct addrinfo const *pick = res;
	for (struct addrinfo const *r = res; r; r = r->ai_next) {
		if (r->ai_family == AF_INET) {
			pick = r;
			break;
		}
	}
	memset(out, 0, sizeof(*out));
	memcpy(&out->sa, pick->ai_addr, pick->ai_addrlen);
	out->len = (u32)pick->ai_addrlen;
	freeaddrinfo(res);
	return true;
}

static void addr_v4(u32 const host_order, u16 const port, bust_addr *const out)
{
	memset(out, 0, sizeof(*out));
	struct sockaddr_in *const a = (struct sockaddr_in *)&out->sa;
	a->sin_family = AF_INET;
	a->sin_addr.s_addr = htonl(host_order);
	a->sin_port = htons(port);
	out->len = sizeof(*a);
}

void bust_addr_broadcast(u16 const port, bust_addr *const out) { addr_v4(0xffffffffu, port, out); }
void bust_addr_loopback(u16 const port, bust_addr *const out) { addr_v4(0x7f000001u, port, out); }

/* An IPv4-mapped IPv6 address (::ffff:a.b.c.d, what a dual-stack socket reports) as the IPv4 one. */
static bust_addr addr_plain(bust_addr const *const a)
{
	bust_addr r = *a;
	if (a->sa.ss_family == AF_INET6) {
		struct sockaddr_in6 const *const v6 = (struct sockaddr_in6 const *)&a->sa;
		static u8 const mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
		if (memcmp(v6->sin6_addr.s6_addr, mapped, 12) == 0) {
			u8 const *const b = v6->sin6_addr.s6_addr + 12;
			addr_v4((u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3], ntohs(v6->sin6_port), &r);
		}
	}
	return r;
}

bool bust_addr_equal(bust_addr const *const a, bust_addr const *const b)
{
	bust_addr const x = addr_plain(a), y = addr_plain(b);
	if (x.sa.ss_family != y.sa.ss_family) {
		return false;
	}
	if (x.sa.ss_family == AF_INET) {
		struct sockaddr_in const *const p = (struct sockaddr_in const *)&x.sa, *const q = (struct sockaddr_in const *)&y.sa;
		return p->sin_addr.s_addr == q->sin_addr.s_addr && p->sin_port == q->sin_port;
	}
	struct sockaddr_in6 const *const p = (struct sockaddr_in6 const *)&x.sa, *const q = (struct sockaddr_in6 const *)&y.sa;
	return memcmp(&p->sin6_addr, &q->sin6_addr, sizeof(p->sin6_addr)) == 0 && p->sin6_port == q->sin6_port;
}

u16 bust_addr_port(bust_addr const *const a)
{
	if (a->sa.ss_family == AF_INET6) {
		return ntohs(((struct sockaddr_in6 const *)&a->sa)->sin6_port);
	}
	return ntohs(((struct sockaddr_in const *)&a->sa)->sin_port);
}

void bust_addr_set_port(bust_addr *const a, u16 const port)
{
	if (a->sa.ss_family == AF_INET6) {
		((struct sockaddr_in6 *)&a->sa)->sin6_port = htons(port);
	} else {
		((struct sockaddr_in *)&a->sa)->sin_port = htons(port);
	}
}

void bust_addr_text(bust_addr const *const a, char *const out, int const cap)
{
	bust_addr const p = addr_plain(a);
	char host[64] = "?";
	if (p.sa.ss_family == AF_INET) {
		inet_ntop(AF_INET, &((struct sockaddr_in const *)&p.sa)->sin_addr, host, sizeof(host));
		snprintf(out, (size_t)cap, "%s:%u", host, (unsigned)bust_addr_port(&p));
	} else {
		inet_ntop(AF_INET6, &((struct sockaddr_in6 const *)&p.sa)->sin6_addr, host, sizeof(host));
		snprintf(out, (size_t)cap, "[%s]:%u", host, (unsigned)bust_addr_port(&p));
	}
}

int bust_addr_pack(bust_addr const *const a, u8 *const out)
{
	bust_addr const p = addr_plain(a);
	u16 const port = bust_addr_port(&p);
	if (p.sa.ss_family == AF_INET) {
		out[0] = 4;
		memcpy(out + 1, &((struct sockaddr_in const *)&p.sa)->sin_addr, 4);
		out[5] = (u8)(port >> 8);
		out[6] = (u8)port;
		return 7;
	}
	out[0] = 6;
	memcpy(out + 1, &((struct sockaddr_in6 const *)&p.sa)->sin6_addr, 16);
	out[17] = (u8)(port >> 8);
	out[18] = (u8)port;
	return 19;
}

int bust_addr_unpack(u8 const *const in, int const len, bust_addr *const out)
{
	memset(out, 0, sizeof(*out));
	if (len >= 7 && in[0] == 4) {
		struct sockaddr_in *const a = (struct sockaddr_in *)&out->sa;
		a->sin_family = AF_INET;
		memcpy(&a->sin_addr, in + 1, 4);
		a->sin_port = htons((u16)(in[5] << 8 | in[6]));
		out->len = sizeof(*a);
		return 7;
	}
	if (len >= 19 && in[0] == 6) {
		struct sockaddr_in6 *const a = (struct sockaddr_in6 *)&out->sa;
		a->sin6_family = AF_INET6;
		memcpy(&a->sin6_addr, in + 1, 16);
		a->sin6_port = htons((u16)(in[17] << 8 | in[18]));
		out->len = sizeof(*a);
		return 19;
	}
	return 0;
}
#endif
