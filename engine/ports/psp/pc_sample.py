#!/usr/bin/env python3
"""pc_sample.py: where the PSP build's processor time goes, by sampling the emulated program counter.

    ports/psp/pc_sample.py PORT ELF [--nm PSP_NM] [--samples N] [--after SECONDS] [--every MS] [--top N] [--raw FILE]
        [--window FROM TO]
    ports/psp/pc_sample.py --report ELF RAW... [--nm PSP_NM] [--top N] [--pcs N]

PPSSPPHeadless started with --debugger=PORT waits at the program's start for a debugger. This connects to it (the
websocket debugger, standard library alone), lets the program run, and after `--after` seconds of the host's clock
stops it every `--every` milliseconds, notes the program counter and the emulated clock, and lets it run again, N
times. The addresses are named from the ELF's symbols (psp-nm) and counted by function.

The emulator stops where a time slice of its scheduler ends or a system call returns, whichever comes first after
the request. Between system calls the slices end at the emulated clock's own events, so the samples of code that
computes are even in emulated time and a function's share of them is its share of the processor. A request that
arrives while the emulator itself works inside a system call (the graphics chip's list being run) or while a thread
waits is answered at that call's return: those samples pile up on a few return addresses and say what the emulator
spent, not the program. They are counted apart: an address just after a call (`jal`) of one of the system's own
functions (sce*, the thread library's pte_os*) is such a return (--pcs N lists the most sampled addresses).

Each sample carries the call stack the debugger walks from it. The report lists every function's own samples, then
the samples a function is anywhere on the stack of, then the compiler's arithmetic routines (libgcc's software
floating point and 64-bit helpers, `__adddf3` and the like) charged to the function that called them.

--report counts the samples of earlier runs' --raw files together.

--window FROM TO takes the samples between two values of the emulated clock alone (the clock is looked at five times a
second until FROM, and the run ends past TO): one moment of a round.
"""
import argparse
import base64
import bisect
import collections
import json
import os
import socket
import struct
import subprocess
import sys
import time


class Debugger:
	def __init__(self, port):
		self.s = socket.create_connection(("127.0.0.1", port), timeout=8)
		key = base64.b64encode(os.urandom(16)).decode()
		self.s.sendall((
			"GET /debugger HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
			"Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: debugger.ppsspp.org\r\n\r\n" % (port, key)
		).encode())
		self.buf = b""
		while b"\r\n\r\n" not in self.buf:
			self.buf += self._more()
		head, self.buf = self.buf.split(b"\r\n\r\n", 1)
		if b" 101 " not in head.split(b"\r\n", 1)[0]:
			raise RuntimeError("no websocket: " + head.decode(errors="replace"))

	def _more(self):
		d = self.s.recv(65536)
		if not d:
			raise EOFError("the emulator closed the connection")
		return d

	def _take(self, n):
		while len(self.buf) < n:
			self.buf += self._more()
		out, self.buf = self.buf[:n], self.buf[n:]
		return out

	def send(self, **msg):
		data = json.dumps(msg).encode()
		mask = os.urandom(4)
		n = len(data)
		head = b"\x81" + (bytes([0x80 | n]) if n < 126 else b"\xfe" + struct.pack(">H", n))
		self.s.sendall(head + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(data)))

	def recv(self):
		"""The next text message, as a dict."""
		while True:
			b0, b1 = self._take(2)
			n = b1 & 0x7f
			if n == 126:
				n = struct.unpack(">H", self._take(2))[0]
			elif n == 127:
				n = struct.unpack(">Q", self._take(8))[0]
			mask = self._take(4) if b1 & 0x80 else None
			data = self._take(n)
			if mask:
				data = bytes(b ^ mask[i & 3] for i, b in enumerate(data))
			op = b0 & 0x0f
			if op == 9:   # ping
				self.s.sendall(b"\x8a\x80" + os.urandom(4))
			elif op == 8:
				raise EOFError("the emulator closed the websocket")
			elif op in (1, 2):
				try:
					return json.loads(data)
				except ValueError:
					continue

	def wait(self, event):
		"""The next message of that event; None when the emulator answers with an error instead."""
		while True:
			m = self.recv()
			if m.get("event") == event:
				return m
			if m.get("event") == "error":
				return None


def symbols(nm, elf):
	"""The ELF's functions as sorted (address, name) lists."""
	out = subprocess.run([nm, "-n", "--defined-only", elf], capture_output=True, text=True, check=True).stdout
	addr, name = [], []
	for line in out.splitlines():
		f = line.split()
		if len(f) == 3 and f[1] in "TtWw":
			a = int(f[0], 16)
			if addr and addr[-1] == a:
				continue
			addr.append(a)
			name.append(f[2])
	return addr, name


class Image:
	"""The ELF's loaded bytes, to read an instruction at an address."""

	def __init__(self, elf):
		self.data = open(elf, "rb").read()
		phoff, = struct.unpack_from("<I", self.data, 28)
		phentsize, phnum = struct.unpack_from("<HH", self.data, 42)
		self.load = []
		for i in range(phnum):
			kind, off, vaddr, _, filesz = struct.unpack_from("<IIIII", self.data, phoff + i * phentsize)
			if kind == 1:
				self.load.append((vaddr, off, filesz))

	def word(self, a):
		for vaddr, off, filesz in self.load:
			if vaddr <= a < vaddr + filesz - 3:
				return struct.unpack_from("<I", self.data, off + a - vaddr)[0]
		return 0


SYSTEM = ("sce", "_sce", "pte_os", "SDL_Delay")


def report(elf, nm, pcs, ticks, stacks, top, top_pcs, callers=None, under=None):
	addr, name = symbols(nm, elf)
	image = Image(elf)

	def fn(p):
		i = bisect.bisect_right(addr, p) - 1
		return name[i] if i >= 0 else "?"

	def after_system_call(p):
		w = image.word(p - 8)
		if w >> 26 != 3:   # jal
			return False
		return fn((p & 0xf0000000) | (w & 0x03ffffff) << 2).startswith(SYSTEM)

	if under:   # the samples taken inside this function alone
		kept = [(p, st) for p, st in zip(pcs, stacks) if under in [fn(q) for q in [p] + st[1:]]]
		print("%d of %d samples inside %s" % (len(kept), len(pcs), under))
		pcs, stacks = [k[0] for k in kept], [k[1] for k in kept]
	count = collections.Counter()
	calls = collections.Counter()
	by_pc = collections.Counter(pcs)
	for p in pcs:
		if after_system_call(p):
			calls[fn(p)] += 1
		else:
			count[fn(p)] += 1
	total = sum(count.values())
	span = (ticks[-1] - ticks[0]) if len(ticks) > 1 else 0
	print("%d samples (%d emulated ticks in the last run); %d of code that computes, %d at a system call's return" % (len(pcs), span, total, sum(calls.values())))
	for f, n in count.most_common(top):
		print("%6.2f %%  %5d  %s" % (100.0 * n / max(total, 1), n, f))
	within = collections.Counter()
	helper = collections.Counter()
	helped = 0
	for p, st in zip(pcs, stacks):
		if after_system_call(p):
			continue
		names = [fn(q) for q in [p] + st[1:]]
		for f in set(names):
			within[f] += 1
		if names[0].startswith("__"):
			helped += 1
			helper[next((f for f in names if not f.startswith("__")), "?")] += 1
	print("with the functions they call:")
	for f, n in within.most_common(top):
		print("%6.2f %%  %5d  %s" % (100.0 * n / max(total, 1), n, f))
	print("the compiler's arithmetic routines (%d samples, %.1f %%), by caller:" % (helped, 100.0 * helped / max(total, 1)))
	for f, n in helper.most_common(25):
		print("%6.2f %%  %5d  %s" % (100.0 * n / max(total, 1), n, f))
	print("at a system call's return, by the calling function:")
	for f, n in calls.most_common(12):
		print("          %5d  %s" % (n, f))
	if callers:
		above = collections.Counter()
		for p, st in zip(pcs, stacks):
			if after_system_call(p):
				continue
			names = [fn(q) for q in [p] + st[1:]]
			if callers in names:
				i = names.index(callers)
				above[names[i + 1] if i + 1 < len(names) else "?"] += 1
		print("the callers of %s:" % callers)
		for f, n in above.most_common(15):
			print("%6.2f %%  %5d  %s" % (100.0 * n / max(total, 1), n, f))
	if top_pcs:
		print("the most sampled addresses:")
		for p, n in by_pc.most_common(top_pcs):
			print("          %5d  %08x  %s%s" % (n, p, fn(p), "  (a system call's return)" if after_system_call(p) else ""))


def read_raw(paths):
	pcs, ticks, stacks = [], [], []
	for path in paths:
		with open(path) as f:
			for line in f:
				w = line.split()
				pcs.append(int(w[0], 16))
				ticks.append(int(w[1]))
				stacks.append([int(x, 16) for x in w[2:]])
	return pcs, ticks, stacks


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--report", action="store_true", help="count the samples of --raw files: ELF RAW...")
	ap.add_argument("args", nargs="+")
	ap.add_argument("--nm", default="psp-nm")
	ap.add_argument("--samples", type=int, default=3000)
	ap.add_argument("--after", type=float, default=20.0)
	ap.add_argument("--every", type=float, default=4.0)
	ap.add_argument("--top", type=int, default=60)
	ap.add_argument("--pcs", type=int, default=0)
	ap.add_argument("--callers", help="list the functions that call this one, by samples")
	ap.add_argument("--under", help="count only the samples taken inside this function (it is on their stack)")
	ap.add_argument("--raw", help="write every sample's address and emulated clock here")
	ap.add_argument("--window", type=int, nargs=2, metavar=("FROM", "TO"), help="sample only between these two values of the emulated clock")
	a = ap.parse_args()

	if a.report:
		pcs, ticks, stacks = read_raw(a.args[1:])
		report(a.args[0], a.nm, pcs, ticks, stacks, a.top, a.pcs, a.callers, a.under)
		return 0
	port, elf = int(a.args[0]), a.args[1]
	deadline = time.time() + 60
	while True:
		try:
			d = Debugger(port)
			break
		except OSError:
			if time.time() > deadline:
				raise
			time.sleep(0.2)
	d.send(event="cpu.resume")
	time.sleep(a.after)
	if a.window:
		# the emulated clock looked at now and then until the window opens
		while True:
			d.send(event="cpu.stepping")
			m = d.wait("cpu.stepping")
			tick = int(m.get("ticks", 0)) if m is not None else 0
			d.send(event="cpu.resume")
			d.wait("cpu.resume")
			if tick >= a.window[0]:
				break
			time.sleep(0.2)
	pcs = []
	ticks = []
	stacks = []
	# a connection the emulator drops or stops answering on is opened again (the processor set running first), a few times
	lost = 0
	while len(pcs) < a.samples and lost < 20:
		try:
			d.send(event="cpu.stepping")
			m = d.wait("cpu.stepping")
			if m is not None:
				pc, tick = int(m.get("pc", 0)), int(m.get("ticks", 0))
				d.send(event="hle.backtrace")
				while True:
					m = d.recv()
					if m.get("event") in ("hle.backtrace", "error"):
						break
				if a.window and tick > a.window[1]:
					d.send(event="cpu.resume")
					break
				pcs.append(pc)
				ticks.append(tick)
				stacks.append([int(f.get("pc", 0)) for f in m.get("frames", [])][:24])
			d.send(event="cpu.resume")
			d.wait("cpu.resume")
			time.sleep(a.every / 1000.0)
		except (EOFError, OSError):
			lost += 1
			try:
				d = Debugger(port)
				d.send(event="cpu.resume")
			except OSError:
				break
	if a.raw:
		with open(a.raw, "w") as f:
			for p, t, st in zip(pcs, ticks, stacks):
				f.write("%08x %d %s\n" % (p, t, " ".join("%08x" % q for q in st)))
	report(elf, a.nm, pcs, ticks, stacks, a.top, a.pcs, a.callers)
	return 0


if __name__ == "__main__":
	sys.exit(main())
