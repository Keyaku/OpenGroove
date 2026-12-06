#!/usr/bin/env python3
"""Structure-only describer for the original disc's `DFS_` asset containers.

Redaction posture (see .claude/docs/README.md): this tool reads and reports the
*structure* of a `DFS_` file — the entry-count, the offset/size directory, and
the detected type of each sub-resource — only. It never extracts, decodes, or
emits the bulk payload (images, audio). The asset extractor is tools/formats/dfs_unpack.py,
which writes only into `proprietary/`.

Format (little-endian), the same in all 416 `*.DFS` on the EU disc — see
.claude/docs/formats/Containers.md §"`DFS_` container":

    0x00  char[4]  "DFS_"
    0x04  u32      entry_count
    0x08  entry[entry_count]: { u32 offset, u32 size }   (offset from file start)
    ...   packed sub-resource payloads

Each sub-resource is typed by its leading bytes: TIM image (10 00 00 00), VAB
sound bank ("pBAV"), SEDT sequence table ("SEDT"), or a nested "DBI_" index.

Usage:
    dfs_describe.py <FILE.DFS> [--json]
    dfs_describe.py --scan <dir>        # validate every *.DFS under <dir>
"""

import argparse
import glob
import json
import os
import struct
import sys

MAGIC = b"DFS_"

# Leading-byte signature -> short type name.
SIGNATURES = {
	b"\x10\x00\x00\x00": "TIM",   # PS1 TIM image
	b"pBAV":             "VAB",   # PS1 VAB sound bank ("VABp" little-endian)
	b"SEDT":             "SEDT",  # sequence/clip offset table
	b"DBI_":             "DBI_",  # nested name index
}


def parse(buf: bytes) -> dict:
	if buf[:4] != MAGIC:
		raise ValueError(f"not a DFS_ container (magic={buf[:4]!r})")
	count = struct.unpack_from("<I", buf, 4)[0]
	entries = []
	dir_end = 8 + count * 8
	for i in range(count):
		off, size = struct.unpack_from("<II", buf, 8 + i * 8)
		sig = bytes(buf[off:off + 4])
		entries.append({
			"index": i,
			"offset": off,
			"size": size,
			"type": SIGNATURES.get(sig, "?"),
			"sig": sig.hex(),
		})
	# Structural validation.
	problems = []
	if entries and entries[0]["offset"] != dir_end:
		problems.append(f"first offset 0x{entries[0]['offset']:x} != dir end 0x{dir_end:x}")
	for e in entries:
		if e["offset"] < dir_end or e["offset"] + e["size"] > len(buf):
			problems.append(f"entry {e['index']} out of bounds")
	if entries and entries[-1]["offset"] + entries[-1]["size"] != len(buf):
		problems.append("last entry does not reach EOF")
	return {"count": count, "size": len(buf), "entries": entries, "problems": problems}


def describe(path: str, as_json: bool) -> bool:
	info = parse(open(path, "rb").read())
	if as_json:
		print(json.dumps({"file": os.path.basename(path), **info}, indent=2))
		return not info["problems"]
	print(f"{os.path.basename(path)}: {info['count']} entries, {info['size']} bytes")
	for e in info["entries"]:
		print(f"  [{e['index']:3d}] off=0x{e['offset']:08x} size=0x{e['size']:08x} "
		      f"type={e['type']:5s} sig={e['sig']}")
	for p in info["problems"]:
		print(f"  ! {p}")
	return not info["problems"]


def scan(root: str) -> int:
	files = sorted(glob.glob(os.path.join(root, "**", "*.DFS"), recursive=True))
	bad = 0
	from collections import Counter
	types = Counter()
	for f in files:
		try:
			info = parse(open(f, "rb").read())
		except ValueError as e:
			print(f"  BAD {f}: {e}")
			bad += 1
			continue
		if info["problems"]:
			bad += 1
			print(f"  BAD {os.path.basename(f)}: {'; '.join(info['problems'])}")
		for e in info["entries"]:
			types[e["type"]] += 1
	print(f"scanned {len(files)} DFS files, {bad} with problems")
	print("sub-resource types:", dict(types))
	return 1 if bad else 0


def main() -> int:
	ap = argparse.ArgumentParser(description="Structure-only DFS_ describer.")
	ap.add_argument("path", help="a .DFS file, or a directory with --scan")
	ap.add_argument("--json", action="store_true", help="emit JSON")
	ap.add_argument("--scan", action="store_true", help="validate every *.DFS under the path")
	args = ap.parse_args()
	if args.scan:
		return scan(args.path)
	return 0 if describe(args.path, args.json) else 1


if __name__ == "__main__":
	sys.exit(main())
