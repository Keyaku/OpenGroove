/* sock.h — the sockets the netplay links use, on POSIX and Winsock alike.
 *
 * Non-blocking UDP and stream sockets, addresses as one struct for IPv4 and IPv6, name lookup, broadcast. Everything here
 * is the system's own API (BSD sockets, Winsock 2): no library. .claude/docs/engine/NETPLAY.md "Transports".
 */
#ifndef BUST_NET_SOCK_H
#define BUST_NET_SOCK_H

#include "../util/bust_a_groove.h"

/* A system whose sockets the links cannot use (BUST_NET_NONE, util/machine.h): sock_none.c, where nothing opens, or the
 * port's own over the machine's radio (BUST_NET_ADHOC). */

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET bust_sock;
#define BUST_SOCK_NONE INVALID_SOCKET
#else
#include <netinet/in.h>
#include <sys/socket.h>
typedef int bust_sock;
#define BUST_SOCK_NONE (-1)
#endif

/* An address: IPv4 or IPv6, with its port. */
typedef struct {
	struct sockaddr_storage sa;
	u32 len;
} bust_addr;

/* The sockets' start (Winsock's WSAStartup; nothing elsewhere). False when the system has none. */
bool bust_sock_init(void);

/* A UDP socket bound to `port` (0: any) on every address of `family` (AF_INET, AF_INET6: dual-stack where the system
 * allows), non-blocking. */
bust_sock bust_sock_udp(int family, u16 port);
/* An IPv4 UDP socket on a port other programs listen on too (a multicast group's: net/group.h), non-blocking. */
bust_sock bust_sock_udp_shared(u16 port);
/* A TCP listener on `port`, non-blocking. */
bust_sock bust_sock_listen(int family, u16 port);
/* A non-blocking TCP connect begun; bust_sock_connected says when it is done. */
bust_sock bust_sock_connect(bust_addr const *to);
/* 1 connected, 0 still under way, -1 failed. */
int bust_sock_connected(bust_sock s);
/* An accepted connection, non-blocking; BUST_SOCK_NONE when none waits. */
bust_sock bust_sock_accept(bust_sock listener, bust_addr *from);
void bust_sock_close(bust_sock s);
bool bust_sock_nonblocking(bust_sock s);
bool bust_sock_broadcast(bust_sock s);

/* Datagrams: the bytes sent or received, 0 when nothing waits (or the send would block), -1 on an error. */
int bust_sock_sendto(bust_sock s, void const *buf, int len, bust_addr const *to);
int bust_sock_recvfrom(bust_sock s, void *buf, int cap, bust_addr *from);
/* Streams: as above; -1 also when the other end closed. */
int bust_sock_send(bust_sock s, void const *buf, int len);
int bust_sock_recv(bust_sock s, void *buf, int cap);

/* The port a socket is bound to. */
u16 bust_sock_port(bust_sock s);

/* "host", "host:port", "[v6]:port", "a.b.c.d": looked up (blocking: the system's resolver), `port` when the text has none.
 * False when it does not resolve. */
bool bust_addr_parse(char const *text, u16 port, bust_addr *out);
/* The IPv4 broadcast address on `port`. */
void bust_addr_broadcast(u16 port, bust_addr *out);
/* The loopback address on `port` (tests). */
void bust_addr_loopback(u16 port, bust_addr *out);
bool bust_addr_equal(bust_addr const *a, bust_addr const *b);
u16 bust_addr_port(bust_addr const *a);
void bust_addr_set_port(bust_addr *a, u16 port);
/* "a.b.c.d:port" or "[v6]:port". */
void bust_addr_text(bust_addr const *a, char *out, int cap);
/* The address's 4 or 16 bytes and its port in network order, packed for the wire (family byte first: 4 or 6); the bytes
 * written. And back. */
int bust_addr_pack(bust_addr const *a, u8 *out);
int bust_addr_unpack(u8 const *in, int len, bust_addr *out);

#endif
