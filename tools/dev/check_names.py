#!/usr/bin/env python3
"""No dancer, stage, song or staff name in the repository, checked against the disc's own tables.

	tools/dev/check_names.py [--disc DIR] [--names FILE] [--history]

The names are read at run time and never printed: the EXE's dancer-name table (0x80054d98, fourteen pointers), the credit
table of BIN1/ENDING.DBI (the records at 0x8009e71c of the payload loaded at 0x8009cca8), and, with --names, a names mod's
quoted strings (data/names.bdat: the song titles and the like). Every tracked text file is searched for each name as a
whole word (case-insensitive); --history also searches every line ever added. A hit is printed as its source and index
(exe #3, credits #40, names #2), the file and line (or commit and file), and the name's hash: a name that is an ordinary
word or the game's title goes into ALLOW by that hash, so this file holds no name either. Exits 1 on a hit, 2 without the
disc, 0 otherwise.
"""
import argparse
import os
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
EXE_TABLE, EXE_BASE = 0x80054d98, 0x80010000
DBI_LOAD, DBI_TABLE = 0x8009cca8, 0x8009e71c
# the dancer codes, which the repository uses in place of the names
CODES = {"HEAT", "FRIE", "STRI", "HAM", "KERY", "SYOW", "HIRO", "PINK", "GAS", "KITY", "KAPO", "ROBO", "SHOP", "COLS"}


def fnv(s):
	h = 2166136261
	for c in s.upper().encode():
		h = ((h ^ c) * 16777619) & 0xffffffff
	return h


# names that are the game's title, a credit role or an ordinary word: allowed by hash
ALLOW = {
	0x5583342a,   # the game's title
	0x5f99e3ab, 0xfb366827, 0x93a5e5a7, 0x10681c4c, 0xa564d45f, 0xdb51bb52, 0xfc381e6a, 0x05f5041f,   # credit roles and headings
	0x44d41c7b, 0x8cca7226,   # ordinary words
}


def exe_names(disc):
	path = os.path.join(disc, "SCES_013.13")
	d = open(path, "rb").read()
	off = lambda a: a - EXE_BASE + 0x800
	out = []
	for i in range(14):
		p = struct.unpack_from("<I", d, off(EXE_TABLE) + 4 * i)[0]
		out.append(d[off(p):d.index(b"\0", off(p))].decode("ascii", "replace").strip())
	return out


def credit_names(disc):
	d = open(os.path.join(disc, "BIN1", "ENDING.DBI"), "rb").read()
	if d[:4] != b"DBI_":
		return []
	copy = struct.unpack_from("<I", d, 4)[0]
	body, out = d[12:12 + copy], []
	for i in range(400):
		o = DBI_TABLE - DBI_LOAD + 12 * i
		if o + 12 > copy:
			break
		p = struct.unpack_from("<I", body, o + 8)[0]
		if p < DBI_LOAD or p - DBI_LOAD >= copy:
			break
		so = p - DBI_LOAD
		s = bytes(c for c in body[so:body.index(b"\0", so)] if 32 <= c < 127).decode().strip()
		out.append(s)
	return out


def mod_names(path):
	return [m.strip() for m in re.findall(r'"([^"]+)"', open(path, encoding="utf-8").read())]


def main():
	ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	ap.add_argument("--disc", default=os.path.join(ROOT, "proprietary", "disc", "pal"))
	ap.add_argument("--names", default=None, help="a names mod's data/names.bdat")
	ap.add_argument("--history", action="store_true", help="also every line ever added")
	o = ap.parse_args()
	try:
		sources = {"exe": exe_names(o.disc), "credits": credit_names(o.disc)}
	except OSError as e:
		print(f"no disc tree ({e.filename}): nothing checked")
		return 2
	if o.names:
		sources["names"] = mod_names(o.names)
	terms = [(src, i, re.compile(r"(?<![A-Za-z0-9])" + re.escape(s) + r"(?![A-Za-z0-9])", re.I), fnv(s))
		for src, lst in sources.items() for i, s in enumerate(lst)
		if len(s) >= 3 and s.upper() not in CODES and fnv(s) not in ALLOW]
	print("names: " + ", ".join(f"{k} {len(v)}" for k, v in sources.items()) + f"; {len(terms)} checked")
	hits = 0
	files = subprocess.run(["git", "-C", ROOT, "ls-files"], capture_output=True, text=True).stdout.split("\n")
	for f in files:
		if not f or f.startswith("proprietary/"):
			continue
		try:
			text = open(os.path.join(ROOT, f), encoding="utf-8").read()
		except (OSError, UnicodeDecodeError):
			continue
		for n, line in enumerate(text.split("\n"), 1):
			for src, i, r, h in terms:
				if r.search(line):
					print(f"  {f}:{n}  {src} #{i}  {h:08x}")
					hits += 1
	if o.history:
		log = subprocess.run(["git", "-C", ROOT, "log", "--all", "-p", "--no-color", "--format=COMMIT %h", "-U0"],
			capture_output=True, text=True, errors="replace").stdout
		commit = path = None
		seen = set()
		for line in log.split("\n"):
			if line.startswith("COMMIT "):
				commit = line[7:]
			elif line.startswith("+++ b/"):
				path = line[6:]
			elif line.startswith("+") and not line.startswith("+++"):
				for src, i, r, h in terms:
					if r.search(line) and (commit, path, src, i) not in seen:
						seen.add((commit, path, src, i))
						print(f"  history {commit} {path}  {src} #{i}  {h:08x}")
						hits += 1
	print(f"{hits} hit(s)" if hits else "names check: clean")
	return 1 if hits else 0


if __name__ == "__main__":
	sys.exit(main())
