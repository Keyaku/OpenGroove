#!/usr/bin/env python3
"""disc_image.py — extracts a PlayStation disc image's ISO 9660 files into a disc tree.

The Python twin of engine/src/format/discimg.c (layout: .claude/docs/formats/DiscImage.md). Takes a .cue sheet (its first
data track's .bin), a raw .bin (2352-byte sectors) or a cooked .iso (2048-byte user data). Files with Mode 2 Form 2
sectors (XA music, STR movies) are written as their raw 2352-byte sectors; a cooked image has cut those sectors short,
so it skips them. By default only the English locale's trees are written (PLAYER1F/G/I/S, PLAYER3F/G/I/S,
STAGEF/G/I/S are left out); --lang adds others: letters (`--lang S`, `--lang FGIS`) or `all`. The DUMMY.BIN padding is
always left out. A disc that lacks a language (NTSC-U has E and S) just has fewer trees.

	disc_image.py [--lang LETTERS|all] IMAGE OUT_DIR

As a module, resolve_disc(path) returns a disc tree for either a tree or an image (an image is extracted once into
proprietary/re/disc_from_image/<name>/).
"""
import os
import sys

RAW = 2352
USER = 2048
SYNC = b"\x00" + b"\xff" * 10 + b"\x00"
LOCALES = "FGIS"   # the other-locale letters; E is always written


def skip_set(langs=""):
	"""The top-level entries left out: DUMMY.BIN and the locale trees of every letter not in `langs`."""
	return {"DUMMY.BIN"} | {t + c for c in LOCALES if c not in langs.upper() for t in ("PLAYER1", "PLAYER3", "STAGE")}


SKIP = skip_set()

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(TOOLS))


def parse_cue(cue):
	"""(bin path, sector size, user data offset) of the sheet's first FILE and TRACK."""
	fname, mode = None, None
	with open(cue, "r", errors="replace") as f:
		for line in f:
			s = line.strip()
			if s.startswith("FILE") and fname is None:
				q = s.split('"')
				fname = q[1] if len(q) >= 3 else s.split()[1]
			elif s.startswith("TRACK") and mode is None:
				mode = s.split()[-1]
	if fname is None or mode is None:
		raise ValueError("no FILE / TRACK in %s" % cue)
	table = {"MODE2/2352": (RAW, 24), "MODE1/2352": (RAW, 16), "MODE1/2048": (USER, 0), "MODE2/2048": (USER, 0)}
	if mode not in table:
		raise ValueError("the first track is not a data track: %s" % mode)
	path = fname if os.path.isabs(fname) else os.path.join(os.path.dirname(cue), fname)
	return (path,) + table[mode]


class DiscImage:
	def __init__(self, image):
		if image.lower().endswith(".cue"):
			path, self.sector, self.offset = parse_cue(image)
		else:
			path = image
			size = os.path.getsize(path)
			with open(path, "rb") as f:
				head = f.read(16)
			if size % RAW == 0 and head[:12] == SYNC:
				self.sector, self.offset = RAW, 16 if head[15] == 1 else 24
			elif size % USER == 0:
				self.sector, self.offset = USER, 0
			else:
				raise ValueError("%s: neither 2352- nor 2048-byte sectors" % path)
		self.f = open(path, "rb")
		self.count = os.path.getsize(path) // self.sector
		pvd = self.user(16)
		if pvd[0] != 1 or pvd[1:6] != b"CD001":
			raise ValueError("%s: no ISO 9660 primary volume descriptor at sector 16" % path)
		self.root = (int.from_bytes(pvd[158:162], "little"), int.from_bytes(pvd[166:170], "little"))

	@property
	def raw(self):
		return self.sector == RAW

	def sector_bytes(self, lba):
		if lba >= self.count:
			raise ValueError("sector %d runs past the image" % lba)
		self.f.seek(lba * self.sector)
		return self.f.read(self.sector)

	def user(self, lba):
		return self.sector_bytes(lba)[self.offset:self.offset + USER]

	def is_form2(self, lba, count):
		if self.sector != RAW or self.offset != 24:
			return False
		return any(self.sector_bytes(lba + i)[18] & 0x20 for i in range(count))

	def extract(self, out, log=sys.stderr, langs=""):
		"""Writes the tree under out (English, plus the locale letters in `langs`); returns (files, skipped
		other-locale entries, skipped Form 2 files)."""
		stats = [0, 0, 0]
		os.makedirs(out, exist_ok=True)
		self.skip = skip_set(langs)
		self._walk(self.root[0], self.root[1], out, "", stats, log, 0)
		return tuple(stats)

	def _walk(self, lba, size, out, rel, stats, log, depth):
		if depth > 8:
			return
		for i in range((size + USER - 1) // USER):
			u = self.user(lba + i)
			off = 0
			while off < USER:
				n = u[off]
				if n == 0 or off + n > USER:
					break
				r = u[off:off + n]
				off += n
				nl = r[32]
				name = r[33:33 + nl]
				if nl == 1 and name in (b"\x00", b"\x01"):
					continue
				name = name.decode("ascii", "replace").split(";")[0].rstrip(".")
				if depth == 0 and name in self.skip:
					stats[1] += 1
					continue
				ext, esize = int.from_bytes(r[2:6], "little"), int.from_bytes(r[10:14], "little")
				path = os.path.join(out, name)
				sub = rel + "/" + name if rel else name
				if r[25] & 2:
					os.makedirs(path, exist_ok=True)
					self._walk(ext, esize, path, sub, stats, log, depth + 1)
				else:
					self._file(ext, esize, path, sub, stats, log)

	def _file(self, lba, size, path, rel, stats, log):
		count = (size + USER - 1) // USER
		if self.sector == USER and (rel.startswith("XA/") or rel.startswith("STR/")):
			stats[2] += 1
			print("disc_image: %s holds Mode 2 Form 2 sectors, which a cooked (2048-byte) image has cut short: "
				"extract it from the .bin / .cue" % rel, file=log)
			return
		raw = self.is_form2(lba, count)
		left = size
		with open(path, "wb") as o:
			for i in range(count):
				if raw:
					o.write(self.sector_bytes(lba + i))
				else:
					o.write(self.user(lba + i)[:min(left, USER)])
				left -= min(left, USER)
		stats[0] += 1


def resolve_disc(path):
	"""A disc tree for PATH: PATH itself when it is a directory, else the image extracted (once) under
	proprietary/re/disc_from_image/<image name>/."""
	if os.path.isdir(path):
		return path
	out = os.path.join(ROOT, "proprietary", "re", "disc_from_image", os.path.splitext(os.path.basename(path))[0])
	stamp = os.path.join(out, ".extracted")
	if not os.path.exists(stamp):
		img = DiscImage(path)
		files, loc, form2 = img.extract(out)
		print("disc_image: extracted %d files from %s into %s (left out: %d other-locale, %d Form 2)"
			% (files, path, out, loc, form2), file=sys.stderr)
		open(stamp, "w").close()
	return out


def main():
	args = sys.argv[1:]
	langs = ""
	if len(args) >= 2 and args[0] == "--lang":
		langs = LOCALES if args[1].lower() == "all" else args[1].upper().replace(",", "").replace("E", "")
		bad = [c for c in langs if c not in LOCALES]
		if bad:
			print("disc_image: unknown language letter(s) %s (E F G I S, or all)" % "".join(bad), file=sys.stderr)
			return 2
		args = args[2:]
	if len(args) != 2:
		print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
		print("usage: disc_image.py [--lang LETTERS|all] IMAGE OUT_DIR", file=sys.stderr)
		return 2
	img = DiscImage(args[0])
	if not img.raw:
		print("disc_image: %s is a cooked (2048-byte) image: the music and the movies need the .bin / .cue"
			% args[0], file=sys.stderr)
	files, loc, form2 = img.extract(args[1], langs=langs)
	print("extracted %d files into %s; left out: %d other-locale entries, %d Form 2 files" % (files, args[1], loc, form2))
	return 0


if __name__ == "__main__":
	sys.exit(main())
