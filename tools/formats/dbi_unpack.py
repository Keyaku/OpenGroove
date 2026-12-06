#!/usr/bin/env python3
"""Structure-only unpacker for the original disc's `DBI_` index containers.

Redaction posture (see .claude/docs/README.md): this tool reads and reports the
*structure* of a `DBI_` file — header fields and the NUL-padded ASCII name
table — only. It never extracts or emits the bulk asset payload the container
points at (that lives elsewhere on the disc via the header disc-pointer). Names
are short clip/texture identifiers and are documented in
.claude/docs/formats/Containers.md; everything here is reproducible format description.

Header layout (little-endian u32), the same in every BIN1/*.DBI:

    0x00  magic   "DBI_"
    0x04  u32     byte count from 0x0c to EOF (== filesize - 12)
    0x08  u32     disc pointer (byte offset / LBA into the disc image to the
                  bulk data this index references)
    0x0c  u32     entry/section count (e.g. VIEW=5, SELECT=6)
    0x10  ...     name table: NUL-terminated ASCII clip names, each record
                  zero-padded so its length is a multiple of 4 (i.e. stride =
                  align4(len+1); WIN3 -> 8 bytes, INDIVIDUAL -> 12). GAME.DBI
                  is a 13-byte stub: magic + 0x01 + one disc pointer, no table.

Usage:
    dbi_unpack.py <FILE.DBI> [--json]
"""

import argparse
import json
import struct
import sys

MAGIC = b"DBI_"
HEADER_SIZE = 0x10


def parse_header(buf: bytes) -> dict:
	if buf[:4] != MAGIC:
		raise ValueError(f"not a DBI_ container (magic={buf[:4]!r})")
	size_field, disc_ptr = struct.unpack_from("<II", buf, 4)
	# GAME.DBI is a 13-byte stub: magic + 0x01 + one disc pointer, no count.
	count = struct.unpack_from("<I", buf, 0x0c)[0] if len(buf) >= 0x10 else None
	return {
		"magic": "DBI_",
		"size_field": size_field,
		"size_field_matches": size_field == len(buf) - 0x0c,
		"disc_ptr": disc_ptr,
		"entry_count": count,
		"file_size": len(buf),
	}


def read_names(buf: bytes) -> list:
	"""Walk NUL-terminated, 4-byte-aligned ASCII records from the table start.

	Stops at the first record whose body is not printable ASCII (start of the
	bulk/non-name region) or at EOF.
	"""
	names = []
	off = HEADER_SIZE
	idx = 0
	while off < len(buf):
		end = buf.find(b"\x00", off)
		if end < 0:
			break
		body = buf[off:end]
		if not body or any(b < 0x20 or b > 0x7e for b in body):
			break
		names.append((idx, off, body.decode("ascii")))
		# advance past the name + terminator, rounded up to a 4-byte boundary
		off += (len(body) + 1 + 3) & ~3
		idx += 1
	return names


def main() -> int:
	ap = argparse.ArgumentParser(description=__doc__,
		formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("file")
	ap.add_argument("--json", action="store_true", help="emit JSON")
	args = ap.parse_args()

	with open(args.file, "rb") as fh:
		buf = fh.read()

	hdr = parse_header(buf)
	names = read_names(buf) if len(buf) >= HEADER_SIZE else []

	if args.json:
		json.dump({
			"header": hdr,
			"names": [{"index": i, "offset": o, "name": n} for i, o, n in names],
			"name_table_end": (names[-1][1] + len(names[-1][2]) + 4 if names else HEADER_SIZE),
		}, sys.stdout, indent=2)
		print()
		return 0

	print(f"{args.file}")
	print(f"  magic        {hdr['magic']}")
	print(f"  size_field   0x{hdr['size_field']:x}"
		f" ({'ok' if hdr['size_field_matches'] else 'MISMATCH'}: filesize-12)")
	print(f"  disc_ptr     0x{hdr['disc_ptr']:x}")
	print(f"  entry_count  {hdr['entry_count']}")
	print(f"  file_size    0x{hdr['file_size']:x}")
	print(f"  names parsed {len(names)}"
		f" (table 0x10..0x{(names[-1][1] + len(names[-1][2]) + 4 if names else HEADER_SIZE):x})")
	for i, o, n in names:
		print(f"    [{i:3d}] 0x{o:04x}  {n}")
	return 0


if __name__ == "__main__":
	sys.exit(main())
