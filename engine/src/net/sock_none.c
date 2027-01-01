/* sock_none.c — sock.h where the system has no sockets the links can use: nothing opens, no address resolves. */
#include "sock.h"

#if BUST_NET_NONE && !BUST_NET_ADHOC

#include <string.h>

bool bust_sock_init(void) { return false; }

bust_sock bust_sock_udp(int const family, u16 const port)
{
	(void)family; (void)port;
	return BUST_SOCK_NONE;
}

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

void bust_sock_close(bust_sock const s) { (void)s; }

bool bust_sock_nonblocking(bust_sock const s)
{
	(void)s;
	return false;
}

bool bust_sock_broadcast(bust_sock const s)
{
	(void)s;
	return false;
}

int bust_sock_sendto(bust_sock const s, void const *const buf, int const len, bust_addr const *const to)
{
	(void)s; (void)buf; (void)len; (void)to;
	return -1;
}

int bust_sock_recvfrom(bust_sock const s, void *const buf, int const cap, bust_addr *const from)
{
	(void)s; (void)buf; (void)cap; (void)from;
	return -1;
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

u16 bust_sock_port(bust_sock const s)
{
	(void)s;
	return 0;
}

bool bust_addr_parse(char const *const text, u16 const port, bust_addr *const out)
{
	(void)text; (void)port;
	memset(out, 0, sizeof(*out));
	return false;
}

void bust_addr_broadcast(u16 const port, bust_addr *const out)
{
	(void)port;
	memset(out, 0, sizeof(*out));
}

void bust_addr_loopback(u16 const port, bust_addr *const out)
{
	(void)port;
	memset(out, 0, sizeof(*out));
}

bool bust_addr_equal(bust_addr const *const a, bust_addr const *const b) { return a->len == b->len && !memcmp(&a->sa, &b->sa, sizeof(a->sa)); }

u16 bust_addr_port(bust_addr const *const a)
{
	(void)a;
	return 0;
}

void bust_addr_set_port(bust_addr *const a, u16 const port) { (void)a; (void)port; }

void bust_addr_text(bust_addr const *const a, char *const out, int const cap)
{
	(void)a;
	if (cap > 0) {
		out[0] = 0;
	}
}

int bust_addr_pack(bust_addr const *const a, u8 *const out)
{
	(void)a; (void)out;
	return 0;
}

int bust_addr_unpack(u8 const *const in, int const len, bust_addr *const out)
{
	(void)in; (void)len;
	memset(out, 0, sizeof(*out));
	return 0;
}

#endif
