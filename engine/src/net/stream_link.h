/* stream_link.h — a netplay link over a reliable byte stream: each message is its length (2 bytes, little-endian) and its
 * bytes.
 *
 * The stream is a socket (TCP, a Bluetooth RFCOMM or L2CAP socket on Linux and Windows) or a pipe whose bytes a platform's
 * own API carries (Android's BluetoothSocket, Apple's CoreBluetooth streams, a GATT characteristic pair): the platform's
 * code reads and writes through the pipe's two functions. The stream's own guarantees (delivery, order) are the link's; it
 * adds a keep-alive (an empty message every second) and a time-out (nothing for 12 s). .claude/docs/engine/NETPLAY.md "Streams".
 */
#ifndef BUST_NET_STREAM_LINK_H
#define BUST_NET_STREAM_LINK_H

#include "link.h"
#include "sock.h"

/* A platform's stream: `write` takes what it can (the bytes taken, -1 when the stream is gone), `read` gives what has
 * come (the bytes, 0 none, -1 gone), `close` ends it. Called from the thread that pumps the link. */
typedef struct {
	void *user;
	int (*write)(void *user, u8 const *bytes, int len);
	int (*read)(void *user, u8 *bytes, int cap);
	void (*close)(void *user);
} bust_stream_pipe;

/* A link on a connected socket (the link closes it). `connecting`: a non-blocking connect under way. */
bust_link *bust_stream_link_socket(bust_sock s, bool connecting, char const *what);
/* A link on a socket of packets (L2CAP's SEQPACKET, an LE channel): each write at most `send_max` bytes (the other end's
 * MTU), each read into at least `recv_max` (this end's: a packet is the stream's next bytes). */
bust_link *bust_stream_link_packets(bust_sock s, bool connecting, char const *what, int send_max, int recv_max);
/* A link on a platform's stream. */
bust_link *bust_stream_link_pipe(bust_stream_pipe const *pipe, char const *what);

#endif
