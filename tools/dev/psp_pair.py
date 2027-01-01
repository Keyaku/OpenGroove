#!/usr/bin/env python3
"""The group server two PSP emulators meet at (tools/dev/psp_pair.sh): PPSSPP plays the PSP's ad hoc radio over sockets and
asks a server who is in which group. This one answers what the engine's groups need: log in, connect to a group by name,
leave it, search the groups. The packets are PPSSPP's (Core/HLE/proAdhoc.h), one byte of kind and fixed fields.

	psp_pair.py ADDRESS"""
import selectors
import socket
import sys

PING, LOGIN, CONNECT, DISCONNECT, SCAN, SCANNED, BSSID, CHAT = range(8)
SIZE = {PING: 1, LOGIN: 1 + 6 + 128 + 9, CONNECT: 1 + 8, DISCONNECT: 1, SCAN: 1, CHAT: 1 + 64}
PORT = 27312


class Console:
	def __init__(self, sock, ip):
		self.sock, self.ip, self.data = sock, socket.inet_aton(ip), b""
		self.mac, self.name, self.group = b"", b"", b""


def told(console, other):
	"""`other` is in `console`'s group."""
	console.sock.sendall(bytes([CONNECT]) + other.name + other.mac + other.ip)


def leave(consoles, c):
	for o in consoles:
		if o is not c and c.group and o.group == c.group:
			o.sock.sendall(bytes([DISCONNECT]) + c.ip)
	c.group = b""


def packet(consoles, c, p):
	kind = p[0]
	if kind == LOGIN:
		c.mac, c.name = p[1:7], p[7:135]
		print("login", c.mac.hex(":"), socket.inet_ntoa(c.ip), flush=True)
	elif kind == CONNECT:
		leave(consoles, c)
		others = [o for o in consoles if o is not c and o.group == p[1:9]]
		c.group = p[1:9]
		for o in others:
			told(c, o)
			told(o, c)
		c.sock.sendall(bytes([BSSID]) + (others[0] if others else c).mac)
		print("group", c.group.rstrip(b"\0").decode(), c.mac.hex(":"), "beside", len(others), flush=True)
	elif kind == DISCONNECT:
		leave(consoles, c)
		print("left", c.mac.hex(":"), flush=True)
	elif kind == SCAN:
		first = {}
		for o in consoles:
			if o.group:
				first.setdefault(o.group, o.mac)
		c.sock.sendall(b"".join(bytes([SCAN]) + g + mac for g, mac in first.items()) + bytes([SCANNED]))


def main():
	consoles = []
	sel = selectors.DefaultSelector()
	server = socket.create_server((sys.argv[1], PORT))
	sel.register(server, selectors.EVENT_READ)
	while True:
		for key, _ in sel.select():
			if key.fileobj is server:
				s, (ip, _port) = server.accept()
				c = Console(s, ip)
				consoles.append(c)
				sel.register(s, selectors.EVENT_READ, c)
				continue
			c = key.data
			try:
				got = c.sock.recv(4096)
			except OSError:
				got = b""
			c.data += got
			while c.data and c.data[0] in SIZE and len(c.data) >= SIZE[c.data[0]]:
				n = SIZE[c.data[0]]
				packet(consoles, c, c.data[:n])
				c.data = c.data[n:]
			if not got:
				leave(consoles, c)
				consoles.remove(c)
				sel.unregister(c.sock)
				c.sock.close()


main()
