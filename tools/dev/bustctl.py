#!/usr/bin/env python3
"""bustctl.py — talks to a running build's control socket (make DEBUGD=1, or --console; src/platform/debugd.h).

Any line besides loop / dump goes to the debug console (app/console.h; "help" lists its commands).

    bustctl.py [--pid PID] loop
    bustctl.py [--pid PID] state              (the console's: the battle's numbers)
    bustctl.py [--pid PID] dump
    bustctl.py [--pid PID] lua 'return bust and 1'
    bustctl.py [--pid PID]                     (interactive: one command a line)
    bustctl.py --port 7777 state              (a build started with BUST_CONSOLE=7777: TCP on 127.0.0.1)

Without --pid or --port the newest socket in $XDG_RUNTIME_DIR (else /tmp) is used. --port reaches a remote build
through a forwarded port.
"""
import argparse
import glob
import os
import socket
import sys


def find_socket(pid):
	base = os.environ.get("XDG_RUNTIME_DIR") or "/tmp"
	if pid:
		return os.path.join(base, f"bust_a_groove-{pid}.sock")
	socks = [p for p in glob.glob(os.path.join(base, "bust_a_groove-*.sock")) if os.path.exists(f"/proc/{p.rsplit('-', 1)[1][:-5]}")]
	if not socks:
		sys.exit("no running debuggable build found (make DEBUGD=1, or tools/dev/build-frozen.sh)")
	return max(socks, key=os.path.getmtime)


def ask(sock, f, line):
	sock.sendall(line.encode() + b"\n")
	out = []
	for reply in f:
		reply = reply.rstrip("\n")
		if reply == ".":
			break
		out.append(reply)
	return "\n".join(out)


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--pid", type=int)
	ap.add_argument("--port", type=int, help="TCP port on --host (BUST_CONSOLE=PORT)")
	ap.add_argument("--host", default="127.0.0.1")
	ap.add_argument("command", nargs=argparse.REMAINDER)
	a = ap.parse_args()
	if a.port:
		family, path = socket.AF_INET, (a.host, a.port)
	else:
		family, path = socket.AF_UNIX, find_socket(a.pid)
	with socket.socket(family, socket.SOCK_STREAM) as s:
		s.settimeout(10)
		s.connect(path)
		f = s.makefile("r")
		if a.command:
			print(ask(s, f, " ".join(a.command)))
			return
		print(f"connected to {path}; commands: state, dump, lua <chunk>, help")
		for line in sys.stdin:
			print(ask(s, f, line.rstrip("\n")))


if __name__ == "__main__":
	main()
