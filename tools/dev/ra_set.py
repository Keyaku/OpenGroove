#!/usr/bin/env python3
"""ra_set.py: the RetroAchievements set of a disc, and the console memory it reads.

    tools/dev/ra_set.py --disc TREE                    (the disc's hash and the game the server links it to; no login)
    tools/dev/ra_set.py --disc TREE --user NAME        (logs in, fetches the set, lists it)
    tools/dev/ra_set.py --json FILE                    (lists a set fetched before)

The hash is rcheevos' PlayStation recipe (.claude/docs/engine/RETROACHIEVEMENTS.md "The disc's hash"). With --user the
password is asked on the terminal (never an argument, never kept) or read from RA_PASSWORD; the answer is written
to --out (default proprietary/re/ra/set_<hash>.json: the server's data, kept out of git) and listed: each achievement
with its conditions, then every address the set reads with its size and the achievements that read it. Addresses are
RetroAchievements' numbering (main RAM from 0: add 0x80000000 for the console's).
"""
import argparse
import collections
import getpass
import hashlib
import json
import os
import re
import struct
import sys
import urllib.error
import urllib.parse
import urllib.request

HOST = "https://retroachievements.org/dorequest.php"
AGENT = "OpenGroove/0.6.0 (Linux) ra_set.py"

# a memory reference in a condition: 0x, an optional size letter (none: 16 bits), the address
SIZES = {"": "16", "h": "8", "x": "32", "w": "24", "l": "lower4", "u": "upper4", "m": "bit0", "n": "bit1", "o": "bit2",
	"p": "bit3", "q": "bit4", "r": "bit5", "s": "bit6", "t": "bit7", "k": "bitcount", "g": "32be", "i": "16be", "j": "24be"}
MEMREF = re.compile(r"0x([ hxwlumnopqrstkgij]?)([0-9a-f]{1,8})", re.I)
FLOATREF = re.compile(r"f([fbhilm])([0-9a-f]{1,8})", re.I)


def disc_hash(tree):
	cnf = open(os.path.join(tree, "SYSTEM.CNF"), "rb").read().decode("latin1")
	m = re.search(r"BOOT\s*=\s*(?:cdrom:)?\\*([^\s;]+)", cnf)
	if not m:
		sys.exit("no BOOT line in SYSTEM.CNF")
	name = m.group(1)
	exe = open(os.path.join(tree, name), "rb").read()
	if exe[:8] != b"PS-X EXE":
		sys.exit(name + " is not a PS-X EXE")
	size = struct.unpack_from("<I", exe, 28)[0] + 2048
	return name, hashlib.md5(name.encode() + exe[:size]).hexdigest()


def ask(params, post=False):
	data = urllib.parse.urlencode(params)
	req = urllib.request.Request(HOST if post else HOST + "?" + data, data=data.encode() if post else None, headers={"User-Agent": AGENT})
	try:
		with urllib.request.urlopen(req, timeout=30) as r:
			return json.load(r)
	except urllib.error.HTTPError as e:
		try:
			return json.load(e)
		except ValueError:
			sys.exit("the server answered %d" % e.code)


def refs(text):
	"""The (address, size) pairs a condition string reads."""
	out = []
	for size, addr in MEMREF.findall(text):
		out.append((int(addr, 16), SIZES.get(size.lower().strip(), size)))
	for size, addr in FLOATREF.findall(text):
		out.append((int(addr, 16), "float" + size.lower()))
	return out


def listing(data):
	print("%s (game %s, console %s)" % (data.get("Title"), data.get("GameId"), data.get("ConsoleId")))
	by_addr = collections.defaultdict(lambda: (set(), set()))
	count = 0
	for s in data.get("Sets") or []:
		print("\nset %s (%s): %d achievements, %d leaderboards" % (s.get("AchievementSetId"), s.get("Type"),
			len(s.get("Achievements") or []), len(s.get("Leaderboards") or [])))
		for a in s.get("Achievements") or []:
			count += 1
			print("\n  %s  %s (%s points%s)\n    %s\n    %s" % (a["ID"], a["Title"], a.get("Points"),
				"" if a.get("Flags") == 3 else ", unofficial", a.get("Description"), a.get("MemAddr")))
			for addr, size in refs(a.get("MemAddr") or ""):
				by_addr[addr][0].add(size)
				by_addr[addr][1].add(a["ID"])
	rich = data.get("RichPresencePatch") or ""
	for addr, size in refs(rich):
		by_addr[addr][0].add(size)
		by_addr[addr][1].add("rich")
	print("\n%d achievements read %d addresses%s:\n" % (count, len(by_addr), " (rich presence counted)" if rich else ""))
	for addr in sorted(by_addr):
		sizes, users = by_addr[addr]
		print("  0x%06x  %-12s %s" % (addr, ",".join(sorted(sizes)), " ".join(str(u) for u in sorted(users, key=str))))


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--disc")
	ap.add_argument("--user")
	ap.add_argument("--json")
	ap.add_argument("--out")
	args = ap.parse_args()
	if args.json:
		listing(json.load(open(args.json, encoding="utf-8")))
		return
	if not args.disc:
		ap.error("--disc or --json")
	name, md5 = disc_hash(args.disc)
	print("%s  %s" % (name, md5))
	if not args.user:
		print("game %s" % ask({"r": "gameid", "m": md5}).get("GameID"))
		return
	password = os.environ.get("RA_PASSWORD") or getpass.getpass("RetroAchievements password for %s: " % args.user)
	login = ask({"r": "login2", "u": args.user, "p": password}, post=True)
	if not login.get("Success"):
		sys.exit("login refused: %s" % login.get("Error"))
	data = ask({"r": "achievementsets", "u": login["User"], "t": login["Token"], "m": md5}, post=True)
	if not data.get("Success"):
		sys.exit("no set: %s" % data.get("Error"))
	out = args.out or os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "proprietary", "re", "ra", "set_%s.json" % md5)
	os.makedirs(os.path.dirname(out), exist_ok=True)
	with open(out, "w", encoding="utf-8") as f:
		json.dump(data, f, indent=1)
	print("written: %s\n" % os.path.normpath(out))
	listing(data)


if __name__ == "__main__":
	main()
