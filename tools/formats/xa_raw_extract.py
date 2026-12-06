#!/usr/bin/env python3
"""Extracts the disc's XA/*.XA files as RAW 2352-byte sectors from the .bin.

The ISO's logical view (2048 bytes per sector) keeps only the first 16 of an
XA sector's 18 sound groups, so music decoded from it plays 18/16 = 1.125x
fast (see .claude/docs/formats/Audio.md). The raw sectors from the
.bin keep all 18 groups and the subheader.

This tool writes asset content: point --out at a directory under
`proprietary/` (git-ignored). It reads the ISO9660 directory out of the
.bin itself, so no mount and no external tool is needed.

    python3 tools/formats/xa_raw_extract.py "Bust a Groove.bin" --out DIR/XA

The same holds for the STR movies, whose video and audio sectors are
interleaved Mode 2 sectors: `--subdir STR --prefix ""` writes them raw too
(2352-byte sectors, which ffmpeg's psxstr demuxer and the engine's STR reader
take).
"""
import argparse
import os
import struct
import sys

RAW = 2352
LOGICAL = 2048
# A Mode 2 Form 1 sector: 12 sync + 4 header + 8 subheader, then 2048 data.
DATA_OFFSET = 24


def read_logical(f, lba):
	f.seek(lba * RAW + DATA_OFFSET)
	return f.read(LOGICAL)


def read_dir(f, lba, size):
	data = b""
	for i in range((size + LOGICAL - 1) // LOGICAL):
		data += read_logical(f, lba + i)
	data = data[:size]
	entries = []
	pos = 0
	while pos < len(data):
		n = data[pos]
		if n == 0:
			# The rest of this sector is padding; go to the next one.
			pos = (pos // LOGICAL + 1) * LOGICAL
			continue
		rec = data[pos:pos + n]
		elba = struct.unpack_from("<I", rec, 2)[0]
		esize = struct.unpack_from("<I", rec, 10)[0]
		flags = rec[25]
		name = rec[33:33 + rec[32]].decode("ascii", "replace")
		entries.append((name, elba, esize, bool(flags & 2)))
		pos += n
	return entries


def main():
	ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	ap.add_argument("bin")
	ap.add_argument("--out", required=True, help="output directory (under proprietary/)")
	ap.add_argument("--subdir", default="XA", help="disc directory to read (default XA)")
	ap.add_argument("--prefix", default="DANCEXA", help="only files whose name starts with this")
	ap.add_argument("--only", default="", help="only this file name (e.g. OPENING.STR)")
	args = ap.parse_args()

	os.makedirs(args.out, exist_ok=True)
	with open(args.bin, "rb") as f:
		pvd = read_logical(f, 16)
		if pvd[1:6] != b"CD001":
			sys.exit("not an ISO9660 image")
		root = pvd[156:190]
		rlba = struct.unpack_from("<I", root, 2)[0]
		rsize = struct.unpack_from("<I", root, 10)[0]
		xa_dir = None
		for name, lba, size, isdir in read_dir(f, rlba, rsize):
			if isdir and name.upper() == args.subdir.upper():
				xa_dir = (lba, size)
		if not xa_dir:
			sys.exit("no %s directory" % args.subdir)
		for name, lba, size, isdir in read_dir(f, *xa_dir):
			if isdir or not name.upper().startswith(args.prefix.upper()):
				continue
			if args.only and name.split(";")[0].upper() != args.only.upper():
				continue
			out = os.path.join(args.out, name.split(";")[0])
			nsect = size // LOGICAL
			f.seek(lba * RAW)
			with open(out, "wb") as o:
				o.write(f.read(nsect * RAW))
			print("%s: %d raw sectors from LBA %d" % (out, nsect, lba))


if __name__ == "__main__":
	main()
